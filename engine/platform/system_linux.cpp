module;

#include <sys/utsname.h>

#include <format>
#include <fstream>
#include <iterator>
#include <string>

module ngine.platform;

import ngine.core;

namespace ngine::platform {

namespace {

std::string read_text(const char* path) {
    std::ifstream file{path};
    return {std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

} // namespace

SystemInfo system_info() {
    SystemInfo info;
    info.cpu = detail::parse_cpuinfo(read_text("/proc/cpuinfo"));
    info.memory_bytes = detail::parse_meminfo_total(read_text("/proc/meminfo"));
    info.os = detail::parse_os_release_name(read_text("/etc/os-release"));
    utsname name{};
    if (uname(&name) == 0) {
        info.os += info.os.empty() ? "" : ", ";
        info.os += std::format("{} {}", name.sysname, name.release);
    }
    return info;
}

ProcessMemory process_memory() {
    return detail::parse_process_status(read_text("/proc/self/status"));
}

bool prioritize_this_thread() noexcept {
    return false;
}

} // namespace ngine::platform
