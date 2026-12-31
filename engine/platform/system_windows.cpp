module;

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
// Nach windows.h.
#include <psapi.h>

#include <bit>
#include <charconv>
#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

// Ältere Windows-SDKs kennen diese Werte von IsProcessorFeaturePresent() noch nicht (winnt.h).
#ifndef PF_SSE4_2_INSTRUCTIONS_AVAILABLE
#define PF_SSE4_2_INSTRUCTIONS_AVAILABLE 38
#endif
#ifndef PF_AVX_INSTRUCTIONS_AVAILABLE
#define PF_AVX_INSTRUCTIONS_AVAILABLE 39
#endif
#ifndef PF_AVX2_INSTRUCTIONS_AVAILABLE
#define PF_AVX2_INSTRUCTIONS_AVAILABLE 40
#endif
#ifndef PF_AVX512F_INSTRUCTIONS_AVAILABLE
#define PF_AVX512F_INSTRUCTIONS_AVAILABLE 41
#endif
#ifndef PF_ARM_SVE_INSTRUCTIONS_AVAILABLE
#define PF_ARM_SVE_INSTRUCTIONS_AVAILABLE 46
#endif

module ngine.platform;

import ngine.core;

namespace ngine::platform {

namespace {

std::string narrow(std::wstring_view text) {
    if (text.empty()) {
        return {};
    }
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                         nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<usize>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size,
                        nullptr, nullptr);
    return result;
}

// Zeichenkette aus der Registry unter HKEY_LOCAL_MACHINE, ohne Leerzeichen am Ende (Intel füllt
// den Namen der CPU damit auf). Leer, wenn der Wert fehlt.
std::string registry_text(const wchar_t* key, const wchar_t* value) {
    DWORD size = 0;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, value, RRF_RT_REG_SZ, nullptr, nullptr, &size) !=
        ERROR_SUCCESS) {
        return {};
    }
    std::wstring text(size / sizeof(wchar_t), L'\0');
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, value, RRF_RT_REG_SZ, nullptr, text.data(), &size) !=
        ERROR_SUCCESS) {
        return {};
    }
    text.resize(size / sizeof(wchar_t));
    while (!text.empty() && (text.back() == L'\0' || text.back() == L' ')) {
        text.pop_back();
    }
    return narrow(text);
}

void count_cores(CpuInfo& cpu) {
    DWORD size = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &size);
    std::vector<std::byte> buffer(size);
    if (size == 0 ||
        !GetLogicalProcessorInformationEx(
            RelationProcessorCore,
            reinterpret_cast<SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buffer.data()), &size)) {
        return;
    }
    // Ein Eintrag je Kern; seine Masken nennen die Hardware-Threads, auch über Prozessorgruppen.
    for (DWORD offset = 0; offset < size;) {
        const auto* entry = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(
            buffer.data() + offset);
        ++cpu.physical_cores;
        for (WORD group = 0; group < entry->Processor.GroupCount; ++group) {
            cpu.logical_cores +=
                static_cast<u32>(std::popcount(entry->Processor.GroupMask[group].Mask));
        }
        offset += entry->Size;
    }
}

std::vector<std::string> simd_features() {
    // Reihenfolge wie simd_feature_names.
    constexpr DWORD features[] = {
        PF_SSE4_2_INSTRUCTIONS_AVAILABLE,   PF_AVX_INSTRUCTIONS_AVAILABLE,
        PF_AVX2_INSTRUCTIONS_AVAILABLE,     PF_AVX512F_INSTRUCTIONS_AVAILABLE,
        PF_ARM_NEON_INSTRUCTIONS_AVAILABLE, PF_ARM_SVE_INSTRUCTIONS_AVAILABLE};
    static_assert(std::size(features) == std::size(simd_feature_names));
    std::vector<std::string> names;
    for (usize i = 0; i < std::size(features); ++i) {
        if (IsProcessorFeaturePresent(features[i])) {
            names.emplace_back(simd_feature_names[i]);
        }
    }
    return names;
}

std::string os_name() {
    constexpr const wchar_t* key = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    std::string name = registry_text(key, L"ProductName");
    const std::string display = registry_text(key, L"DisplayVersion");
    const std::string build = registry_text(key, L"CurrentBuildNumber");
    u32 build_number = 0;
    std::from_chars(build.data(), build.data() + build.size(), build_number);
    // Windows 11 heißt in der Registry weiter „Windows 10“; erkennbar am Build ab 22000.
    if (build_number >= 22000 && name.starts_with("Windows 10")) {
        name.replace(0, 10, "Windows 11");
    }
    if (!display.empty()) {
        name += " " + display;
    }
    if (!build.empty()) {
        name += ", Build " + build;
    }
    return name;
}

} // namespace

SystemInfo system_info() {
    SystemInfo info;
    info.cpu.model = registry_text(L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                                   L"ProcessorNameString");
    count_cores(info.cpu);
    info.cpu.simd_features = simd_features();
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (GlobalMemoryStatusEx(&memory)) {
        info.memory_bytes = memory.ullTotalPhys;
    }
    info.os = os_name();
    return info;
}

ProcessMemory process_memory() {
    PROCESS_MEMORY_COUNTERS counters{};
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)) == 0) {
        return {};
    }
    return {.resident_bytes = counters.WorkingSetSize,
            .peak_resident_bytes = counters.PeakWorkingSetSize};
}

bool prioritize_this_thread() noexcept {
    return SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL) != 0;
}

} // namespace ngine::platform
