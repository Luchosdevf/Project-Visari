/* Replay private dispatcher traces without a device, disc or guest pointers. */
#include "command_stream.h"
#include "rsx_texture_layout.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static rsx_dispatch seed, expected, reference, candidate;
static k3_word* words;
static u32 count;

static int valid_state(const rsx_dispatch* state)
{
    static const rsx_dispatch_sink empty;
    return !memcmp(&state->sink, &empty, sizeof empty) &&
           state->inline_len <= RSX_DSP_INLINE_MAX_BYTES;
}

static int load(FILE* f)
{
    k3_header h;
    if (!fread(&h, sizeof h, 1, f) || h.magic != K3_MAGIC || h.version != 1 ||
        h.state_size != sizeof seed || !h.words || h.words > K3_MAX_WORDS) return 0;
    count = h.words;
    const size_t bytes = count * sizeof(*words);
    words = malloc(bytes);
    if (!words || !fread(&seed, sizeof seed, 1, f) || !fread(words, bytes, 1, f) ||
        !fread(&expected, sizeof expected, 1, f) || fgetc(f) != EOF || ferror(f) ||
        !valid_state(&seed) || !valid_state(&expected)) return 0;
    u32 sum = k3_checksum(&seed, sizeof seed, 2166136261u);
    sum = k3_checksum(words, bytes, sum);
    if (h.checksum != k3_checksum(&expected, sizeof expected, sum)) return 0;
    u32 transforms = 0, blocks = 0, draws = 0, clears = 0;
    for (u32 i = 0; i < count;) {
        const k3_word w = words[i];
        if ((w.method & 3) || w.method > 0xfffc) return 0;
        if (!w.count) {
            if (w.step) return 0;
            draws += w.method == 0x1808 && !w.arg;
            clears += w.method == 0x1d94;
            ++i;
            continue;
        }
        if (w.count > count-i || !k3_transform_kind(w.method, w.count, w.step)) return 0;
        for (u32 j = 1; j < w.count; ++j)
            if (words[i+j].count || words[i+j].step ||
                words[i+j].method != w.method+j*w.step) return 0;
        transforms += w.count;
        ++blocks;
        i += w.count;
    }
    printf("%u methods, %u transform words in %u packets, %u ENDs, %u clears\n",
           count, transforms, blocks, draws, clears);
    return 1;
}

static u32 packet(rsx_dispatch* dst, u32 i)
{
    const k3_word w = words[i];
    if (!w.count) {
        rsx_dispatch_method(dst, w.method, w.arg);
        return i+1;
    }
    const int kind = k3_transform_kind(w.method, w.count, w.step);
    for (u32 j = 0; j < w.count; ++j)
        k3_transform_word(dst, w.method+j*w.step, words[i+j].arg, kind);
    return i+w.count;
}

static int verify(void)
{
    reference = candidate = seed;
    for (u32 i = 0; i < count;) {
        const u32 next = packet(&candidate, i);
        const int transform = words[i].count != 0;
        for (; i < next; ++i) rsx_dispatch_method(&reference, words[i].method, words[i].arg);
        /* Generic methods are identical. Check each substituted packet
         * before any subsequent draw can consume the new state. */
        if (transform && memcmp(&reference, &candidate, sizeof reference)) {
            fprintf(stderr, "divergence after word %u\n", i);
            return 0;
        }
    }
    return !memcmp(&reference, &expected, sizeof reference) &&
           !memcmp(&candidate, &expected, sizeof candidate);
}

static double bench(int hybrid)
{
    const clock_t start = clock();
    for (unsigned n = 0; n < 100; ++n) {
        candidate = seed;
        if (hybrid) {
            for (u32 i = 0; i < count;) i = packet(&candidate, i);
        } else {
            for (u32 i = 0; i < count; ++i)
                rsx_dispatch_method(&candidate, words[i].method, words[i].arg);
        }
    }
    return (clock()-start)*10.0/CLOCKS_PER_SEC;
}

static int textures(FILE* file)
{
    size_t budget = 128u << 20, total = 0;
    u32 last = 0, levels = 0;
    k3_texture t;
    while (fread(&t, sizeof t, 1, file)) {
        static const k3_texture end;
        if (!memcmp(&t, &end, sizeof t)) {
            if (!levels || fgetc(file) != EOF || ferror(file)) return 0;
            printf("%u levels: %zu decoded texture bytes matched\n", levels, total);
            return 1;
        }
        const size_t bytes = sizeof t + (size_t)t.source_bytes + t.decoded_bytes;
        if (bytes > budget || t.method_count < last || t.method_count > count ||
            !t.width || !t.height || t.width > 16384 || t.height > 16384 ||
            t.format > 255 || t.rgba > 1) return 0;
        rsx_tex_layout layout;
        rsx_texture_layout_pitched(t.format, t.width, t.height, t.pitch, &layout);
        if (layout.row_bytes != t.pitch || (size_t)t.pitch * layout.rows != t.source_bytes ||
            (size_t)layout.dst_row_bytes * layout.rows != t.decoded_bytes) return 0;
        u8* data = malloc((size_t)t.source_bytes + 2u*t.decoded_bytes);
        if (!data) return 0;
        u8* want = data + t.source_bytes;
        u8* out = want + t.decoded_bytes;
        int ok = fread(data, t.source_bytes + t.decoded_bytes, 1, file) == 1;
        if (ok) {
            rsx_texture_decode(out, layout.dst_row_bytes, data, t.width, t.height, &layout, t.rgba);
            ok = !memcmp(want, out, t.decoded_bytes);
        }
        free(data);
        if (!ok) {
            fprintf(stderr, "texture %u at method %u: short read or mismatch\n", levels, t.method_count);
            return 0;
        }
        budget -= bytes;
        total += t.decoded_bytes;
        last = t.method_count;
        ++levels;
    }
    return 0;
}

int main(int argc, char** argv)
{
    if (argc != 2 && argc != 3) {
        fprintf(stderr, "usage: visari-replay FRAME.vsr [FRAME.vsr.tex]\n");
        return 2;
    }
    FILE* f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    const int valid = load(f);
    fclose(f);
    if (!valid || !verify()) {
        fprintf(stderr, "%s\n", valid ? "dispatcher state mismatch" : "invalid stream");
        free(words);
        return 1;
    }
    puts("dispatcher state matched; rendering and guest memory not replayed");
    if (argc == 3) {
        FILE* tex = fopen(argv[2], "rb");
        const int ok = tex && textures(tex);
        if (tex) fclose(tex);
        if (!ok) {
            fprintf(stderr, "texture replay failed: %s\n", argv[2]);
            free(words);
            return 1;
        }
    }
    for (int i = 0; i < 4; ++i) {
        const int hybrid = i == 1 || i == 2;
        printf("%s %.4f ms/replay\n", hybrid ? "hybrid" : "legacy", bench(hybrid));
    }
    free(words);
}
