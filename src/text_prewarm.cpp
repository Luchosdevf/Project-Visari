// Optional Linux warmup for cold native code seen in a previous QA run.
// Only the process's own named, executable mappings are eligible. The file
// contains relative byte ranges, never pointers or guest addresses.
#ifdef __linux__
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {
struct TextMap {
    std::string name, device;
    unsigned long inode, stamp, offset, size, base;
};

std::vector<TextMap> executable_maps()
{
    std::ifstream maps("/proc/self/maps");
    std::vector<TextMap> result;
    std::string line;
    while (std::getline(maps, line)) {
        TextMap m{};
        unsigned long end;
        char dash;
        std::string perms, path;
        std::istringstream row(line);
        if (!(row >> std::hex >> m.base >> dash >> end >> perms >> m.offset
                  >> m.device >> std::dec >> m.inode) || perms != "r-xp" || dash != '-' ||
            end <= m.base || !std::getline(row >> std::ws, path) || path[0] != '/') continue;
        m.name = path.substr(path.find_last_of('/') + 1);
        if (m.name != "Killzone3Recomp" && m.name != "libvulkan_radeon.so" &&
            m.name != "libc.so.6") continue;
        struct stat info{};
        if (stat(path.c_str(), &info) || info.st_ino != m.inode) continue;
        m.stamp = info.st_mtim.tv_sec * 1000000000UL + info.st_mtim.tv_nsec;
        m.size = end - m.base;
        result.push_back(m);
    }
    return result;
}
}

void k3_prewarm_text()
{
    const char* profile = std::getenv("PS3_K3_TEXT_PROFILE");
    if (!profile || !*profile) return;
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    const long page = sysconf(_SC_PAGESIZE);
    std::ifstream input(profile, std::ios::ate);
    if (!input || input.tellg() > (1 << 20) || page <= 0) return;
    input.seekg(0);
    std::string magic, line;
    long recorded;
    if (!(input >> magic >> recorded) || magic != "K3TEXT1" || page != recorded) return;
    std::getline(input, line);
    const auto maps = executable_maps();
    constexpr unsigned long budget = 64UL << 20;
    unsigned long requested = 0, accepted = 0, skipped = 0;
    while (std::getline(input, line)) {
        if (line.empty() || line[0] == '#') continue;
        TextMap key{};
        unsigned long off, bytes;
        std::istringstream row(line);
        if (!(row >> key.name >> key.device >> key.inode >> key.stamp >> key.offset >>
              key.size >> off >> bytes) || !bytes || off % page || bytes % page ||
            off >= key.size || bytes > key.size - off || bytes > budget - requested) {
            ++skipped;
            continue;
        }
        bool matched = false;
        for (const auto& m : maps) {
            if (key.inode != m.inode || key.stamp != m.stamp || key.device != m.device ||
                key.offset != m.offset || key.size != m.size || key.name != m.name) continue;
            matched = true;
            requested += bytes;
            if (!madvise(reinterpret_cast<void*>(m.base + off), bytes, MADV_WILLNEED))
                accepted += bytes;
            break;
        }
        if (!matched) ++skipped;
    }
    std::fprintf(stderr, "[k3] native text WILLNEED: %lu/%lu KiB accepted, %lu skipped ranges, %.3f ms\n",
                 accepted/1024, requested/1024, skipped,
                 std::chrono::duration<double, std::milli>(Clock::now()-start).count());
}
#endif
