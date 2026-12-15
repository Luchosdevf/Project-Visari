#include "command_stream.h"
#include "index_stream.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>

int k3_recording;
static k3_word* words;
static u32 used, packet_count, packet_step;
static rsx_dispatch initial;
static FILE* indices;
static size_t index_bytes;
static FILE* textures;
static size_t texture_bytes;

static FILE* open_capture(const char* path, const char* suffix)
{
    char name[4096];
    int n = snprintf(name, sizeof name, "%s%s", path, suffix);
    if (n <= 0 || n >= (int)sizeof name) return NULL;
    int fd = open(name, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0) return NULL;
    FILE* file = fdopen(fd, "wb");
    if (!file) close(fd);
    return file;
}

void k3_record_texture(k3_texture info, const void* source, const void* decoded)
{
    if (!textures) return;
    info.method_count = used;
    const size_t size = sizeof info + (size_t)info.source_bytes + info.decoded_bytes;
    if (size > (128u << 20) - texture_bytes ||
        !fwrite(&info, sizeof info, 1, textures) ||
        !fwrite(source, info.source_bytes, 1, textures) ||
        !fwrite(decoded, info.decoded_bytes, 1, textures)) {
        fclose(textures);
        textures = NULL;
        return;
    }
    texture_bytes += size;
}

void k3_record_indices(const rsx_vertex_ref* refs, u32 count)
{
    if (!indices) return;
    size_t size = (size_t)count * sizeof(*refs);
    if (size > (64u << 20) - index_bytes || !fwrite(&count, sizeof count, 1, indices) ||
        !fwrite(refs, size, 1, indices)) {
        fclose(indices);
        indices = NULL;
        return;
    }
    index_bytes += size;
}

u32 k3_checksum(const void* data, size_t bytes, u32 hash)
{
    const u8* p = data;
    while (bytes--) hash = (hash ^ *p++) * 16777619u;
    return hash;
}

void k3_packet(u32 count, u32 step)
{
    packet_count = count;
    packet_step = step;
}

void k3_record(u32 method, u32 arg)
{
    if (used >= K3_MAX_WORDS) {
        used = K3_MAX_WORDS + 1;
        return;
    }
    words[used++] = (k3_word){method, arg, packet_count, packet_step};
    packet_count = packet_step = 0;
}

/* Called only by the serialized FIFO walker after the QA trace marker. */
void k3_frame_boundary(const rsx_dispatch* bank)
{
    static unsigned frame;
    const char* path = getenv("PS3_K3_CAPTURE_STREAM");
    if (!path || !*path || !bank) return;
    if (!k3_recording) {
        if (++frame != 4) return;
        words = malloc(sizeof(*words) * K3_MAX_WORDS);
        if (!words) return;
        initial = *bank;
        indices = open_capture(path, ".idx");
        textures = open_capture(path, ".tex");
        memset(&initial.sink, 0, sizeof initial.sink);
        k3_recording = 1;
        return;
    }
    k3_recording = 0;
    if (textures) {
        const k3_texture end = {0};
        fwrite(&end, sizeof end, 1, textures);
        fclose(textures);
        textures = NULL;
    }
    if (indices) {
        const u32 end = 0;
        fwrite(&end, sizeof end, 1, indices);
        fclose(indices);
        indices = NULL;
    }
    if (used && used <= K3_MAX_WORDS) {
        static rsx_dispatch final;
        final = *bank;
        memset(&final.sink, 0, sizeof final.sink);
        const size_t size = used * sizeof(*words);
        u32 sum = k3_checksum(&initial, sizeof initial, 2166136261u);
        sum = k3_checksum(words, size, sum);
        sum = k3_checksum(&final, sizeof final, sum);
        const k3_header header = {K3_MAGIC, 1, sizeof initial, used, sum};
        FILE* file = open_capture(path, "");
        if (file) {
            int ok = fwrite(&header, sizeof header, 1, file) &&
                     fwrite(&initial, sizeof initial, 1, file) &&
                     fwrite(words, size, 1, file) &&
                     fwrite(&final, sizeof final, 1, file);
            if (fclose(file) || !ok) unlink(path);
            else fprintf(stderr, "[visari] captured %u dispatch words\n", used);
        }
    }
    free(words);
    words = NULL;
}
