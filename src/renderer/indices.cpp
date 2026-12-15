#include "index_stream.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {
using Draw = std::vector<rsx_vertex_ref>;
using Frame = std::vector<Draw>;

struct Scratch {
    rsx_vertex_remap map{};
    rsx_vertex_ref* compact = nullptr;
    u32 capacity = 0;
    ~Scratch() {
        rsx_vertex_remap_destroy(&map);
        free(compact);
    }
    u32 run(const Draw& input) {
        if (!k3_reserve_indices(&map, &compact, &capacity, input.size()))
            throw std::bad_alloc();
        u32 count = 0;
        for (u32 i = 0; i < input.size(); ++i)
            k3_push_index(&map, compact, &count, i, input[i].vertex_id, input[0].base_index);
        return count;
    }
};

Frame read_frame(const char* path) {
    std::ifstream file(path, std::ios::binary);
    Frame frame;
    size_t budget = 64u << 20;
    for (;;) {
        u32 n;
        if (!file.read(reinterpret_cast<char*>(&n), sizeof n))
            throw std::runtime_error("missing end marker");
        if (!n) break;
        const size_t bytes = size_t(n)*sizeof(rsx_vertex_ref);
        if (n < 2 || bytes > budget || frame.size() >= 65536)
            throw std::runtime_error("invalid draw size");
        budget -= bytes;
        Draw& draw = frame.emplace_back(n);
        if (!file.read(reinterpret_cast<char*>(draw.data()), bytes))
            throw std::runtime_error("short draw");
        for (auto ref : draw)
            if (ref.vertex_id > 65535 || ref.base_index != draw.front().base_index)
                throw std::runtime_error("not a single-base U16 draw");
    }
    if (frame.empty() || file.peek() != EOF) throw std::runtime_error("invalid frame");
    return frame;
}

void verify(const Frame& frame) {
    Scratch reference, fused;
    size_t total = 0, unique = 0;
    for (const auto& input : frame) {
        Draw copy = input;
        u32 n = 0;
        if (!rsx_vertex_remap_u16(&reference.map, copy.data(), copy.size(), &n) ||
            fused.run(input) != n ||
            memcmp(copy.data(), fused.compact, n*sizeof(rsx_vertex_ref)) ||
            memcmp(reference.map.occurrence_to_unique, fused.map.occurrence_to_unique,
                   input.size()*sizeof(u32)))
            throw std::runtime_error("index remap mismatch");
        total += input.size();
        unique += n;
    }
    printf("%zu draws: %zu references, %zu unique, all maps and prefixes matched\n",
           frame.size(), total, unique);
}

// Immutable snapshots only. No worker touches guest memory or submits draws.
void bench(const Frame& frame, unsigned workers) {
    constexpr unsigned iterations = 40;
    std::vector<std::thread> threads;
    const auto start = std::chrono::steady_clock::now();
    for (unsigned id = 0; id < workers; ++id) {
        threads.emplace_back([&, id] {
            Scratch local;
            for (unsigned i = 0; i < iterations; ++i)
                for (size_t draw = id; draw < frame.size(); draw += workers)
                    local.run(frame[draw]);
        });
    }
    for (auto& thread : threads) thread.join();
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
    printf("%u worker(s): %.3f ms/frame throughput (offline only)\n",
           workers, elapsed.count()*1000/iterations);
}
}

int main(int argc, char** argv) try {
    if (argc != 2) throw std::runtime_error("usage: visari-indices FRAME.vsr.idx | --self-test");
    if (!strcmp(argv[1], "--self-test")) {
        Frame frame(3);
        for (u32 i = 0; i < 65536; ++i) frame[0].push_back({65535-i, 0xffffffff});
        frame[0].push_back({0, 0xffffffff});
        frame[1] = {{0, 123}, {65535, 123}, {0, 123}, {42, 123}};
        frame[2] = Draw(100000, {65535, 0});
        verify(frame);
    } else {
        auto frame = read_frame(argv[1]);
        verify(frame);
        for (unsigned workers : {1, 2, 2, 1}) bench(frame, workers);
    }
    return 0;
} catch (const std::exception& err) {
    fprintf(stderr, "%s\n", err.what());
    return 1;
}
