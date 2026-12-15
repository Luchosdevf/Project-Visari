#include "display.h"

#include <SDL2/SDL.h>
#include <cairo.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <glob.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/resource.h>
#endif

namespace {
using Clock = std::chrono::steady_clock;
constexpr unsigned ink = 0x10151a, white = 0xf1f5f6, muted = 0xa6b4bf;
constexpr unsigned amber = 0xffad43, rail = 0x303c46;
std::atomic<unsigned> focus_shift{0};

void color(cairo_t* c, unsigned rgb)
{
    cairo_set_source_rgb(c, (rgb >> 16) / 255., ((rgb >> 8) & 255) / 255., (rgb & 255) / 255.);
}

void box(cairo_t* c, int x, int y, int w, int h, unsigned rgb)
{
    color(c, rgb);
    cairo_rectangle(c, x, y, w, h);
    cairo_fill(c);
}

void text(cairo_t* c, int x, int y, int size, unsigned rgb, const char* s, bool right = false)
{
    color(c, rgb);
    cairo_select_font_face(c, "DejaVu Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(c, size);
    cairo_text_extents_t ext{};
    if (right) cairo_text_extents(c, s, &ext);
    cairo_move_to(c, x - ext.x_advance, y);
    cairo_show_text(c, s);
}

// RADV's device-wide busy percentage. Missing telemetry is not zero load.
int gpu_busy()
{
    static FILE* file = [] {
        glob_t paths{};
        FILE* f = nullptr;
        if (!glob("/sys/class/drm/card*/device/gpu_busy_percent", 0, nullptr, &paths)) {
            for (size_t i = 0; i < paths.gl_pathc && !f; ++i)
                f = std::fopen(paths.gl_pathv[i], "r");
        }
        globfree(&paths);
        return f;
    }();
    int value;
    if (!file) return -1;
    std::rewind(file);
    return std::fscanf(file, "%d", &value) == 1 ? value : -1;
}
}

ShaderProgress::ShaderProgress(bool interactive)
{
    if (!interactive || SDL_InitSubSystem(SDL_INIT_VIDEO)) return;
    window = SDL_CreateWindow("Project Visari", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                              540, 174, SDL_WINDOW_SHOWN);
    if (!window) SDL_QuitSubSystem(SDL_INIT_VIDEO);
    else update(0, 0);
}

ShaderProgress::~ShaderProgress()
{
    if (window) {
        SDL_DestroyWindow(window);
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
    }
}

void ShaderProgress::update(size_t done, size_t total)
{
    if (!window) return;
    unsigned now = SDL_GetTicks();
    if (next_draw && scanning == (total == 0) && (!total || done < total) &&
        !SDL_TICKS_PASSED(now, next_draw)) return;
    next_draw = now + 50;
    scanning = !total;
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_QUIT ||
            (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_ESCAPE))
            std::exit(0);
    }
    SDL_Surface* dst = SDL_GetWindowSurface(window);
    if (!dst) return;
    auto* image = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 540, 174);
    auto* c = cairo_create(image);
    box(c, 0, 0, 540, 174, ink);
    box(c, 28, 25, 4, 13, amber);
    text(c, 42, 36, 12, amber, "PROJECT VISARI");
    text(c, 28, 80, 23, white, scanning ? "Buscando shaders" : "Preparando shaders");
    box(c, 28, 101, 484, 7, rail);
    if (total) {
        char label[80];
        const double fraction = double(done) / total;
        std::snprintf(label, sizeof label, "%u%%", unsigned(100 * fraction));
        text(c, 512, 80, 23, white, label, true);
        box(c, 28, 101, int(484 * fraction), 7, amber);
        std::snprintf(label, sizeof label, "%zu / %zu procesados", done, total);
        text(c, 28, 140, 13, muted, label);
    }
    text(c, 512, 140, 12, muted, "Esc   Salir", true);
    cairo_destroy(c);
    cairo_surface_flush(image);
    if (auto* src = SDL_CreateRGBSurfaceWithFormatFrom(cairo_image_surface_get_data(image),
            540, 174, 32, cairo_image_surface_get_stride(image), SDL_PIXELFORMAT_ARGB8888)) {
        SDL_BlitScaled(src, nullptr, dst, nullptr);
        SDL_UpdateWindowSurface(window);
        SDL_FreeSurface(src);
    }
    cairo_surface_destroy(image);
}

extern "C" unsigned visari_dof_shift()
{
    return focus_shift.load(std::memory_order_relaxed);
}

// Called only by the Vulkan window presenter. No guest texture or readback
// is modified. Reuse the raster across presents and refresh at most four times/s.
extern "C" const void* visari_hud(unsigned* width, unsigned* height, int rgba, int toggle)
{
    static bool visible = [] {
        const char* v = std::getenv("PS3_K3_HUD");
        return !v || std::strcmp(v, "0") != 0;
    }();
    static Clock::time_point start{}, previous{}, drawn{};
    static const bool trace = [] {
        const char* v = std::getenv("PS3_K3_HUD_TRACE");
        return v && !std::strcmp(v, "1");
    }();
    static std::clock_t cpu_start;
    static unsigned frames;
    static std::array<double, 52> history{};
    static constexpr int w = 260, h = 86;
    alignas(16) static unsigned char pixels[w * h * 4];
    static int last_format = -1;
    if (toggle == 2) {
        const unsigned old = visari_dof_shift();
        const unsigned shift = old == 0 ? 1 : old == 1 ? 8 : 0;
        focus_shift.store(shift, std::memory_order_relaxed);
        std::fprintf(stderr, "[post] DoF gather radius: %d%%\n", 100 >> shift);
        drawn = {};
        return nullptr;
    }
    if (toggle) {
        visible = !visible;
        if (!trace) previous = {};
        history.fill(0);
        return nullptr;
    }
    if (!visible && !trace) return nullptr;
    const auto now = Clock::now();
#ifdef __linux__
    // Sample only traced window presentations. Resource deltas cover the
    // whole process; thread CPU is specific to the presenter/FIFO worker.
    if (trace) {
        static rusage last{};
        static timespec last_thread{};
        rusage usage{};
        timespec thread{};
        if (!getrusage(RUSAGE_SELF, &usage) && !clock_gettime(CLOCK_THREAD_CPUTIME_ID, &thread)) {
            if (previous != Clock::time_point{} && now - previous >= std::chrono::milliseconds(250)) {
                const auto ms = [](timeval t) { return t.tv_sec*1000.0 + t.tv_usec/1000.0; };
                std::fprintf(stderr, "[hud-stall] t=%.6f ms=%.2f presenter_ms=%.2f process_ms=%.2f "
                             "major=%ld inblock=%ld oublock=%ld voluntary=%ld involuntary=%ld\n",
                             std::chrono::duration<double>(now.time_since_epoch()).count(),
                             std::chrono::duration<double, std::milli>(now-previous).count(),
                             (thread.tv_sec-last_thread.tv_sec)*1000.0 + (thread.tv_nsec-last_thread.tv_nsec)/1e6,
                             ms(usage.ru_utime) + ms(usage.ru_stime) - ms(last.ru_utime) - ms(last.ru_stime),
                             usage.ru_majflt-last.ru_majflt,
                             usage.ru_inblock-last.ru_inblock, usage.ru_oublock-last.ru_oublock,
                             usage.ru_nvcsw-last.ru_nvcsw, usage.ru_nivcsw-last.ru_nivcsw);
            }
            last = usage;
            last_thread = thread;
        }
    }
#endif
    if (previous == Clock::time_point{}) {
        start = now;
        cpu_start = std::clock();
        frames = 0;
        drawn = {};
    } else {
        ++frames;
        std::move(history.begin()+1, history.end(), history.begin());
        history.back() = std::chrono::duration<double, std::milli>(now-previous).count();
        if (trace)
            std::fprintf(stderr, "[hud] t=%.6f ms=%.4f dof=%u\n",
                         std::chrono::duration<double>(now.time_since_epoch()).count(),
                         history.back(), 100u >> visari_dof_shift());
    }
    previous = now;
    if (!visible) return nullptr;
    *width = w;
    *height = h;
    if (last_format == rgba && now-drawn < std::chrono::milliseconds(250)) return pixels;
    last_format = rgba;
    drawn = now;
    auto* image = cairo_image_surface_create_for_data(pixels, CAIRO_FORMAT_ARGB32, w, h, w*4);
    auto* c = cairo_create(image);
    box(c, 0, 0, w, h, ink);
    box(c, 0, 0, 3, h, amber);
    const double elapsed = std::chrono::duration<double>(now-start).count();
    char value[64] = "-- FPS";
    if (frames) std::snprintf(value, sizeof value, "%.1f FPS", frames / elapsed);
    text(c, 14, 25, 18, white, value);
    if (frames) std::snprintf(value, sizeof value, "%.1f ms", 1000 * elapsed / frames);
    text(c, 248, 25, 16, amber, frames ? value : "-- ms", true);
    double peak = std::max(33.33, *std::max_element(history.begin(), history.end()));
    for (unsigned i = 0; i < history.size(); ++i) {
        int bar = int(20 * history[i] / peak);
        box(c, 14+i*4, 55-bar, 3, bar, history[i] > 33.34 ? amber : muted);
    }
    text(c, 248, 52, 10, muted, "F3", true);
    std::snprintf(value, sizeof value, "F4 DoF %u%%", 100u >> visari_dof_shift());
    text(c, 169, 75, 11, amber, value, true);
    const auto cpu = std::clock();
    static const long cores = std::max(1L, sysconf(_SC_NPROCESSORS_ONLN));
    if (frames) std::snprintf(value, sizeof value, "CPU  %.0f%%",
                             100. * (cpu-cpu_start) / CLOCKS_PER_SEC / elapsed / cores);
    text(c, 14, 75, 13, muted, frames ? value : "CPU  --");
    int busy = gpu_busy();
    if (busy >= 0) std::snprintf(value, sizeof value, "GPU  %d%%", busy);
    text(c, 248, 75, 13, muted, busy >= 0 ? value : "GPU  --", true);
    cairo_destroy(c);
    cairo_surface_flush(image);
    cairo_surface_destroy(image);
    if (rgba)
        for (int i = 0; i < w*h*4; i += 4) std::swap(pixels[i], pixels[i+2]);
    if (elapsed >= 1.) {
        start = now;
        cpu_start = cpu;
        frames = 0;
    }
    return pixels;
}
