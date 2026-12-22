#include "sample.hpp"

#include <arpa/inet.h>
#include <dirent.h>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/in.h>
#include <unistd.h>

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace terminal_activity {
namespace {
namespace fs = std::filesystem;

double now_seconds() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string read_file(const fs::path& path) {
  std::ifstream f(path);
  return f ? std::string(std::istreambuf_iterator<char>(f), {}) : std::string();
}

// "Key: 123 kB" (meminfo) or "key 123" (vmstat) lines, as numbers by key.
std::unordered_map<std::string, uint64_t> read_keyed(const char* path) {
  std::unordered_map<std::string, uint64_t> out;
  std::ifstream f(path);
  std::string key;
  uint64_t value = 0;
  while (f >> key >> value) {
    if (key.ends_with(':')) key.pop_back();
    out[key] = value;
    f.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
  }
  return out;
}

void read_cpu(Snapshot& s) {
  std::ifstream f("/proc/stat");
  std::string line;
  while (std::getline(f, line)) {
    // Per-core lines are "cpuN user nice system idle iowait irq softirq ..."; "cpu " is the total.
    if (!line.starts_with("cpu") || line.size() < 4 || line[3] == ' ') continue;
    std::istringstream in(line.substr(line.find(' ')));
    uint64_t user = 0, nice = 0, system = 0, idle = 0, iowait = 0, irq = 0, softirq = 0;
    in >> user >> nice >> system >> idle >> iowait >> irq >> softirq;
    // Ticks wrap like macOS's 32-bit ones, so model.cpp's differences still hold.
    s.cores.push_back({static_cast<uint32_t>(user), static_cast<uint32_t>(system + irq + softirq),
                       static_cast<uint32_t>(idle + iowait), static_cast<uint32_t>(nice)});
  }
}

void read_memory(Snapshot& s) {
  Memory& m = s.memory;
  auto info = read_keyed("/proc/meminfo");  // in kB
  auto kb = [&](const char* key) { return info[key] * 1024; };
  m.total = kb("MemTotal");
  m.app = kb("AnonPages");
  m.wired = kb("SUnreclaim") + kb("KernelStack") + kb("PageTables");
  m.compressed = kb("Zswap");
  m.cached = kb("Buffers") + kb("Cached") + kb("SReclaimable");
  m.used = m.app + m.wired + m.compressed;
  m.free = kb("MemFree");
  m.swap_total = kb("SwapTotal");
  m.swap_used = m.swap_total - std::min(m.swap_total, kb("SwapFree"));
  auto vm = read_keyed("/proc/vmstat");
  m.pageins = vm["pgmajfault"];  // faults that read from disk
  m.pageouts = vm["pswpout"];
  m.faults = vm["pgfault"];
}

void read_interfaces(Snapshot& s) {
  std::ifstream f("/proc/net/dev");
  std::string line;
  while (std::getline(f, line)) {
    const auto colon = line.find(':');
    if (colon == std::string::npos) continue;  // the two header lines
    Interface i;
    i.name = line.substr(line.find_first_not_of(' '), colon - line.find_first_not_of(' '));
    std::istringstream in(line.substr(colon + 1));
    uint64_t skip = 0;
    in >> i.in_bytes;
    for (int k = 0; k < 7; ++k) in >> skip;  // the rest of the receive columns
    in >> i.out_bytes;
    const unsigned long flags = std::strtoul(read_file("/sys/class/net/" + i.name + "/flags").c_str(), nullptr, 16);
    i.up = (flags & IFF_UP) != 0;
    i.loopback = (flags & IFF_LOOPBACK) != 0;
    s.interfaces.push_back(std::move(i));
  }
}

std::string read_cpu_model() {
  std::ifstream cpuinfo("/proc/cpuinfo");
  std::string line;
  while (std::getline(cpuinfo, line))
    if (line.starts_with("model name")) return line.substr(line.find(':') + 2);
  return {};
}

void read_host(Snapshot& s) {
  static const std::string cpu_model = read_cpu_model();  // reading it asks every core for its clock speed
  s.cpu_model = cpu_model;
  s.logical_cpus = static_cast<int>(sysconf(_SC_NPROCESSORS_ONLN));
  s.boot_time = read_keyed("/proc/stat")["btime"];
  const double up = std::difftime(std::time(nullptr), static_cast<time_t>(s.boot_time));
  s.uptime_s = up > 0 ? static_cast<uint64_t>(up) : 0;
  double load[1] = {0};
  if (getloadavg(load, 1) == 1) s.load1 = load[0];
}

// Files for one process, read through its open directory. There are thousands of these a sample, so no streams.
struct ProcDir {
  explicit ProcDir(const char* pid) : fd(open((std::string("/proc/") + pid).c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC)) {}
  ~ProcDir() { if (fd >= 0) close(fd); }
  ProcDir(const ProcDir&) = delete;
  ProcDir& operator=(const ProcDir&) = delete;

  // The start of a file, up to 4 KB, which is more than these files hold. Empty if it can't be read.
  std::string read(const char* name) const {
    const int f = openat(fd, name, O_RDONLY | O_CLOEXEC);
    if (f < 0) return {};
    char buf[4096];
    const ssize_t n = ::read(f, buf, sizeof buf);
    close(f);
    return n > 0 ? std::string(buf, static_cast<size_t>(n)) : std::string();
  }

  const int fd;
};

// Where a link points, or empty.
std::string read_link(int dir, const char* name) {
  char buf[4096];
  const ssize_t n = readlinkat(dir, name, buf, sizeof buf);
  return n > 0 ? std::string(buf, static_cast<size_t>(n)) : std::string();
}

// "pid (name) state ppid ...". The name can hold spaces and parentheses.
bool read_stat(Process& p, const ProcDir& dir) {
  const std::string stat = dir.read("stat");
  const auto open = stat.find('('), close = stat.rfind(')');
  if (open == std::string::npos || close == std::string::npos || close + 3 >= stat.size()) return false;
  p.name = stat.substr(open + 1, close - open - 1);
  uint64_t fields[23] = {};  // numbered as in proc(5), from 4: the state, 3, is a letter
  char* at = const_cast<char*>(stat.c_str()) + close + 3;
  for (int n = 4; n <= 22; ++n) fields[n] = std::strtoull(at, &at, 10);
  p.ppid = static_cast<int>(fields[4]);
  static const double ns_per_tick = 1e9 / static_cast<double>(sysconf(_SC_CLK_TCK));
  p.cpu_ns = static_cast<uint64_t>(static_cast<double>(fields[14] + fields[15]) * ns_per_tick);
  p.started = fields[22];
  return true;
}

void read_usage(Process& p, const ProcDir& dir) {
  static const uint64_t page = static_cast<uint64_t>(sysconf(_SC_PAGESIZE));
  const std::string statm = dir.read("statm");  // "size resident shared ..."
  char* at = const_cast<char*>(statm.c_str());
  std::strtoull(at, &at, 10);
  const uint64_t resident = std::strtoull(at, &at, 10), shared = std::strtoull(at, &at, 10);
  p.resident = resident * page;
  p.footprint = (resident - std::min(resident, shared)) * page;  // memory only this process holds
  // Readable only for our own processes, unless running as root.
  const std::string io = dir.read("io");
  auto value = [&io](const char* key) {
    const auto found = io.find(key);
    return found == std::string::npos ? 0 : std::strtoull(io.c_str() + found + std::strlen(key), nullptr, 10);
  };
  p.disk_read = value("\nread_bytes:");
  p.disk_written = value("\nwrite_bytes:");
}

// Socket inodes a process holds, from its open files. Readable only for our own processes, unless root.
void read_socket_inodes(const ProcDir& dir, size_t process, std::unordered_map<uint64_t, size_t>& owners) {
  const int fd = openat(dir.fd, "fd", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd < 0) return;
  DIR* files = fdopendir(fd);
  if (!files) {
    close(fd);
    return;
  }
  char target[32];  // long enough for "socket:[inode]"
  while (const dirent* file = readdir(files)) {
    const ssize_t n = readlinkat(fd, file->d_name, target, sizeof target - 1);
    if (n < 9 || std::memcmp(target, "socket:[", 8) != 0) continue;
    target[n] = '\0';
    owners[std::strtoull(target + 8, nullptr, 10)] = process;
  }
  closedir(files);
}

const char* tcp_state_name(int state) {
  // The kernel's TCP_* states, from 1, named as on macOS.
  static const char* const names[] = {"ESTABLISHED", "SYN_SENT", "SYN_RECEIVED", "FIN_WAIT_1", "FIN_WAIT_2", "TIME_WAIT",
                                      "CLOSED",      "CLOSE_WAIT", "LAST_ACK",   "LISTEN",     "CLOSING"};
  return state >= 1 && state <= 11 ? names[state - 1] : "UNKNOWN";
}

// "0100007F:1F90": the address as the kernel's 32-bit words in hex, then the port.
std::string endpoint(const std::string& hex, bool v6, unsigned& port) {
  const auto colon = hex.find(':');
  port = static_cast<unsigned>(std::strtoul(hex.c_str() + colon + 1, nullptr, 16));
  uint32_t words[4] = {};
  for (size_t w = 0; w < (v6 ? 4u : 1u); ++w) words[w] = static_cast<uint32_t>(std::strtoul(hex.substr(w * 8, 8).c_str(), nullptr, 16));
  char text[INET6_ADDRSTRLEN] = {};
  inet_ntop(v6 ? AF_INET6 : AF_INET, words, text, sizeof text);
  return std::string(text) + ":" + std::to_string(port);
}

void read_connections(const char* table, const char* protocol, bool tcp,
                      const std::unordered_map<uint64_t, size_t>& owners, Snapshot& s) {
  const bool v6 = std::strchr(protocol, '6') != nullptr;
  std::ifstream f(std::string("/proc/net/") + table);
  std::string line, local, remote, state, skip;
  std::getline(f, line);  // the header
  while (std::getline(f, line)) {
    std::istringstream in(line);
    uint64_t inode = 0;
    in >> skip >> local >> remote >> state >> skip >> skip >> skip >> skip >> skip >> inode;
    const auto owner = owners.find(inode);
    if (!in || owner == owners.end()) continue;
    Process& p = s.processes[owner->second];
    Connection c;
    c.pid = p.pid;
    c.process = p.name;
    c.protocol = protocol;
    unsigned port = 0;
    c.local = endpoint(local, v6, port);
    const std::string peer = endpoint(remote, v6, port);
    if (port != 0) c.remote = peer;
    if (tcp) c.state = tcp_state_name(static_cast<int>(std::strtol(state.c_str(), nullptr, 16)));
    ++p.sockets;
    s.connections.push_back(std::move(c));
  }
}

void read_processes(Snapshot& s, bool network) {
  std::unordered_map<uint64_t, size_t> socket_owners;  // inode to index in s.processes
  std::error_code ec;
  for (const auto& entry : fs::directory_iterator("/proc", ec)) {
    const std::string name = entry.path().filename();
    char* end = nullptr;
    const long pid = std::strtol(name.c_str(), &end, 10);
    if (*end != '\0' || pid <= 0) continue;
    Process p;
    p.pid = static_cast<int>(pid);
    const ProcDir dir(name.c_str());
    if (dir.fd < 0 || !read_stat(p, dir)) continue;  // it exited
    // The executable's name, as on macOS; the kernel's 15-character name when that's hidden.
    if (const std::string exe = read_link(dir.fd, "exe"); !exe.empty()) p.name = exe.substr(exe.rfind('/') + 1);
    p.counters = true;
    read_usage(p, dir);
    if (network) read_socket_inodes(dir, s.processes.size(), socket_owners);
    s.processes.push_back(std::move(p));
  }
  if (!network) return;
  read_connections("tcp", "tcp4", true, socket_owners, s);
  read_connections("tcp6", "tcp6", true, socket_owners, s);
  read_connections("udp", "udp4", false, socket_owners, s);
  read_connections("udp6", "udp6", false, socket_owners, s);
}

}  // namespace

Snapshot sample(bool network) {
  Snapshot s;
  s.at = now_seconds();
  s.network_enabled = network;
  s.temperatures = read_temperatures();
  read_cpu(s);
  read_memory(s);
  read_interfaces(s);
  read_host(s);
  read_processes(s, network);
  return s;
}

}  // namespace terminal_activity
