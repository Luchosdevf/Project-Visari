#include "rsx_shader_spirv.h"
#include "display.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;

/* RSPV v1 embeds the original, stage-prefixed HLSL key before the binary.
 * Read only that key here. The runtime compiler validates the version,
 * options and complete SPIR-V binary again before accepting a cache hit. */
bool read_shader_key(const fs::path& path, std::string& key)
{
    constexpr u32 magic = 0x56505352u;
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    std::array<u32, 13> header{};
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(header.data()), sizeof header) ||
        header[0] != magic || header[1] != 1 ||
        header[11] < 2 || header[11] > 1024u * 1024u ||
        header[12] == 0 || header[12] > 256u * 1024u ||
        size != std::streamoff(sizeof header + header[11] + 4u * header[12]))
        return false;

    key.resize(header[11]);
    if (!file.read(key.data(), key.size()) || (key[0] != '0' && key[0] != '1') ||
        key.find('\0') != std::string::npos)
        return false;

    unsigned long long hash = 0xcbf29ce484222325ull;
    for (unsigned char c : key) { hash ^= c; hash *= 0x100000001b3ull; }
    char filename[21];
    std::snprintf(filename, sizeof filename, "%016llx.spv", hash);
    return path.filename() == filename;
}
}

int k3_prewarm_shaders(bool interactive)
{
    if (!rsx_hlsl_to_spirv_available()) return 0;
    const char* cache = std::getenv("PS3RECOMP_SPIRV_CACHE");
    const char* source = std::getenv("PS3_K3_SHADER_SOURCE_CACHE");
    if (!source || !*source) source = cache;
    if (!source || !*source) return 0;

    const char* window = std::getenv("PS3RECOMP_VK_WINDOW");
    ShaderProgress progress(interactive && window && *window == '1');
    std::error_code error;
    fs::directory_iterator it(source, error), end;
    if (error) {
        std::fprintf(stderr, "[shaders] cannot open catalog %s: %s\n",
                     source, error.message().c_str());
        return 1;
    }
    std::vector<fs::path> paths;
    for (; !error && it != end; it.increment(error)) {
        if (it->path().extension() == ".spv") paths.push_back(it->path());
        progress.update(0, 0);
    }
    std::sort(paths.begin(), paths.end());

    std::fprintf(stderr, "[shaders] preparing known programs from %s\n", source);
    const auto start = std::chrono::steady_clock::now();
    std::vector<u32> words(256u * 1024u);
    std::string key;
    unsigned ready = 0, failed = 0, invalid = 0;
    for (const auto& path : paths) {
        progress.update(ready + failed + invalid, paths.size());
        std::error_code type_error;
        if (!fs::is_regular_file(path, type_error) || !read_shader_key(path, key)) {
            ++invalid;
            continue;
        }
        const int stage = key[0] == '0' ? RSX_SHADER_STAGE_VERTEX : RSX_SHADER_STAGE_FRAGMENT;
        u32 count = 0;
        char message[1024] = {};
        if (rsx_hlsl_to_spirv(key.c_str() + 1, stage, words.data(), words.size(),
                              &count, message, sizeof message) || !count) {
            std::fprintf(stderr, "[shaders] %s: %s\n", path.filename().string().c_str(), message);
            ++failed;
        } else if (++ready % 128 == 0) {
            std::fprintf(stderr, "[shaders] %u ready\n", ready);
        }
    }
    progress.update(paths.size(), paths.size());
    if (error) std::fprintf(stderr, "[shaders] catalog read interrupted: %s\n", error.message().c_str());
    RsxSpirvCacheStats stats{};
    rsx_hlsl_to_spirv_cache_stats(&stats);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::fprintf(stderr, "[shaders] %u ready in %.2f s: %u disk hits, %u compiled, "
                 "%u invalid, %u failed\n",
                 ready, seconds, stats.disk_hits, stats.translations, invalid, failed);
    return failed || invalid || error ? 1 : 0;
}
