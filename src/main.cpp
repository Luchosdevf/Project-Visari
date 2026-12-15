/*
 * Project Visari — BCUS98234 1.00 Linux entry point.
 * Adapted from the ps3recomp boot scaffold (see sdk/LICENSE.ps3recomp).
 * The SDK owns guest loading, dispatch and HLE. This port owns the frame
 * clock, render policy, title-specific queue hooks and runtime defaults.
 */

/* The lifter's generated header, which declares ppu_context and the function
 * table. It comes first: everything below is written against that struct. */
#include "ppu_recomp.h"

/* The Win32 names -- Sleep, GetTickCount64, CreateThread, InterlockedIncrement,
 * VirtualAlloc, the scalar typedefs -- from one place. On Windows this is a
 * passthrough to <windows.h>; off Windows the toolkit's shim supplies the same
 * names over pthreads and mmap, so the call sites below are written once. */
#include "win32_compat.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <sys/mman.h>   /* mmap: the guest arena, see alloc_guest_vm */
#endif

#ifdef _WIN32
/* timeBeginPeriod: <windows.h> arrives with WIN32_LEAN_AND_MEAN set, which
 * excludes the multimedia timer API, so it is asked for by name -- and after
 * windows.h, since timeapi.h uses UINT. No shim exists off Windows because
 * there is nothing to shim: the 15.6 ms default timer granularity this works
 * around is a Windows problem. */
#include <timeapi.h>
#endif

/* ---------------------------------------------------------------------------
 * What the scaffold gives this file
 * -----------------------------------------------------------------------*/
extern "C" {
uint32_t ppu_load_elf(const char* path);      /* ELF -> guest RAM, returns entry OPD */
void     ppu_recomp_register(void);           /* generated: lifted table -> address map */
void     ppu_hle_init(void);                  /* firmware import NID -> HLE handler */
void     ppu_sysprx_register(void);           /* boot-critical CRT (sys_initialize_tls, ...) */
void     ppu_fs_register(void);               /* cellFs over the real game directory */
void     killzone3_register_spurs_queue(void);
void     lv2_init_syscalls(void);             /* the lv2 syscall table */
int      ppu_run(uint32_t entry_opd, uint32_t stack_top);
void     cellGame_init_from_paramsfo(const char* sfo_path);   /* libs/system/cellGame.c */

extern const char* ppu_vfs_root;              /* host dir the PS3 mount points map into */

/* The status the guest handed to sys_process_exit. A title that exits that way
 * never returns through ppu_run, so this is only read on the path where the
 * entry function unwound instead. */
extern int     g_sys_process_exit_called;
extern int32_t g_sys_process_exit_code;

/* Host-provided symbols the runtime and the HLE libraries link against. */
uint8_t* vm_base = nullptr;
extern uint32_t ppu_vm_size;                  /* ppu_loader.cpp: the OOB guard */

/* Guest-callback dispatch. g_ps3_guest_caller is the hook the HLE runtime
 * calls back into recompiled code through -- cellSysutil events and the GCM
 * vblank/flip handlers. ppu_guest_call does the OPD -> dispatch. */
typedef void (*ps3_guest_caller_fn)(uint32_t, uint64_t, uint64_t, uint64_t, uint64_t,
                                    uint64_t, uint64_t, uint64_t, uint64_t);
extern ps3_guest_caller_fn g_ps3_guest_caller;
uint64_t ppu_guest_call(uint32_t, uint64_t, uint64_t, uint64_t, uint64_t,
                        uint64_t, uint64_t, uint64_t, uint64_t);

/* The GCM half of the frame clock. */
void     cellGcmTickVBlank(void);
void     cellGcmTickFlip(void);
int      cellGcm_take_flip_pending(void);
void     cellGcm_rsx_process_fifo(void);      /* drain get -> put */
void     cellGcm_fifo_kick_wait(unsigned ms);
unsigned cellGcm_flip_request_count(void);
}

/* ---------------------------------------------------------------------------
 * RSX present backend
 * -----------------------------------------------------------------------*/
/* Each backend exposes the same three entry points for the frame clock. */
#if defined(PS3RECOMP_RSX_VULKAN)
extern "C" int  rsx_vulkan_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" void rsx_vulkan_backend_present(void);
extern "C" int  rsx_vulkan_backend_pump_messages(void);
#  define rsx_backend_init    rsx_vulkan_backend_init
#  define rsx_backend_present rsx_vulkan_backend_present
#  define rsx_backend_pump    rsx_vulkan_backend_pump_messages
#  define RSX_BACKEND_NAME    "Vulkan"
#elif defined(_WIN32)
extern "C" int  rsx_d3d12_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" void rsx_d3d12_backend_present(void);
extern "C" int  rsx_d3d12_backend_pump_messages(void);
#  define rsx_backend_init    rsx_d3d12_backend_init
#  define rsx_backend_present rsx_d3d12_backend_present
#  define rsx_backend_pump    rsx_d3d12_backend_pump_messages
#  define RSX_BACKEND_NAME    "D3D12"
#elif defined(__APPLE__)
extern "C" int  rsx_metal_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" void rsx_metal_backend_present(void);
extern "C" int  rsx_metal_backend_pump_messages(void);
#  define rsx_backend_init    rsx_metal_backend_init
#  define rsx_backend_present rsx_metal_backend_present
#  define rsx_backend_pump    rsx_metal_backend_pump_messages
#  define RSX_BACKEND_NAME    "Metal"
#else
extern "C" int  rsx_null_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" void rsx_null_backend_present(void);
extern "C" int  rsx_null_backend_pump_messages(void);
#  define rsx_backend_init    rsx_null_backend_init
#  define rsx_backend_present rsx_null_backend_present
#  define rsx_backend_pump    rsx_null_backend_pump_messages
#  define RSX_BACKEND_NAME    "null (headless software)"
#endif

/* ---------------------------------------------------------------------------
 * Configuration
 * -----------------------------------------------------------------------*/
/* The flat VM must span every region the PS3 memory map uses, not just the
 * game image: sys_ppu_thread_create puts thread stacks at 0xD0000000, so a
 * smaller arena makes every spawned thread's stack access out of bounds. */
#define VM_SIZE       0x100010000ull   /* the full 32-bit guest space + a 64K guard */
#define STACK_TOP     0x0FF00000u      /* main-thread stack, below the 0x10000000 segment */
#define WINDOW_WIDTH  1280
#define WINDOW_HEIGHT 720

/* ---------------------------------------------------------------------------
 * Frame clock
 * -----------------------------------------------------------------------*/
/* On real hardware the RSX raises a vblank interrupt about 60 times a second
 * and that is what drives the game's frame loop. With no RSX it is synthesized
 * here: a host thread calls cellGcmTickVBlank/TickFlip, which invoke the
 * handlers the guest registered, and drains the GCM FIFO. Without this the
 * title initialises, registers its handlers and then waits forever.
 *
 * The ticks are driven off real elapsed time rather than off how long present()
 * took. A hidden or occluded window makes present block hard, and pacing the
 * ticks behind it paces the whole game behind it. */
static volatile LONG g_frames_presented = 0;

/* Frames handed to the backend at a guest FLIP boundary -- one per frame the
 * guest actually finished. The presents made before the guest's first flip, so
 * a fresh window is not left blank through a long boot, carry no guest frame
 * and are deliberately not counted. */
extern "C" unsigned ppu_boot_frames_presented(void)
{
    return (unsigned)g_frames_presented;
}

static void present_guest_frame(void)
{
    rsx_backend_present();
    /* This thread increments and guest threads read, so interlocked rather
     * than a volatile ++, which on arm64 is neither atomic nor a fence. */
    InterlockedIncrement(&g_frames_presented);
}

/* Auto-reset: a PUT arriving between the drain and the wait remains signalled.
 * The event is only a scheduling hint. The walker must reread the actual JUMP
 * and service labels and fences on its usual thread. Lifetime: whole process. */
static HANDLE post_link_event;
extern "C" void k3_post_link_written(void)
{
    if (post_link_event) SetEvent(post_link_event);
}

#ifdef __linux__
void k3_prewarm_text();
#endif

static DWORD WINAPI frame_clock(LPVOID)
{
    const char* wake = getenv("PS3_K3_FIFO_WAKE");
    const bool fifo_wake = wake && wake[0] == '1';
    const char* fast = getenv("PS3_K3_FIFO_FAST_POLL");
    const bool fast_poll = fast && !strcmp(fast, "1");
    const char* title = getenv("PS3_TITLE");
    if (!title || !*title) title = "Project Visari — Killzone 3 (BCUS98234)";

    int rsx_ok = (rsx_backend_init(WINDOW_WIDTH, WINDOW_HEIGHT, title) == 0);
#ifdef __linux__
    if (rsx_ok) k3_prewarm_text(); // RADV is mapped now, before the first tick.
#endif
    fprintf(stderr, "[rsx] %s backend init %s\n", RSX_BACKEND_NAME,
            rsx_ok ? "OK -- window open" : "FAILED");

    unsigned  last_flip = 0;
    ULONGLONG next_tick = GetTickCount64();
    const char* trace = getenv("PS3_K3_HUD_TRACE");
    const bool trace_stalls = trace && !strcmp(trace, "1");
    ULONGLONG checkpoint = next_tick;
    auto stage_done = [&](const char* stage) {
        if (!trace_stalls) return;
        const auto end = GetTickCount64();
        if (end - checkpoint >= 250)
            fprintf(stderr, "[frame-stall] stage=%s ms=%llu last_flip=%u\n",
                    stage, (unsigned long long)(end - checkpoint), last_flip);
        checkpoint = end;
    };

    for (;;) {
        // Poll for new work more often after boot. Only next_tick drives
        // VBlank; do not synthesize flips or advance a parked FIFO.
        const unsigned delay = fast_poll && last_flip ? 2 : 4;
        if (post_link_event) WaitForSingleObject(post_link_event, delay);
        else if (fifo_wake) cellGcm_fifo_kick_wait(delay);
        else Sleep(delay);
        stage_done("wait");
        ULONGLONG now = GetTickCount64();

        int fired = 0;
        while ((long long)(now - next_tick) >= 0 && fired < 240) {
            cellGcmTickVBlank();
            cellGcmTickFlip();
            stage_done("tick");
            /* Present a pending flip BEFORE draining any further. The flip
             * fires at a get==put frame boundary on the guest thread, so the
             * batch held right now is exactly the completed frame; presenting
             * after the drain races the guest's next-frame writes and shows a
             * mixed one. */
            if (rsx_ok && cellGcm_take_flip_pending()) {
                present_guest_frame();
                stage_done("present");
                last_flip = cellGcm_flip_request_count();
            }
            /* Drain the FIFO every tick. This is what writes the RSX sync-fence
             * labels the game's per-frame logic blocks on, so it has to keep
             * advancing at 60 Hz even while present() throttles. */
            if (rsx_ok) cellGcm_rsx_process_fifo();
            stage_done("fifo");
            next_tick += 16;             /* ~60 Hz */
            fired++;
        }
        if (fired >= 240) next_tick = now;   /* fell too far behind -- resync */

        /* Drain at the outer cadence too, not only on the 16 ms tick: titles
         * fence every render pass on a label the drain writes, and one wave of
         * those at 16 ms apiece paces the guest into single-figure frame rates.
         * The real RSX writes them in microseconds. */
        if (rsx_ok) {
            if (cellGcm_take_flip_pending()) {
                present_guest_frame();
                stage_done("present");
                last_flip = cellGcm_flip_request_count();
            }
            cellGcm_rsx_process_fifo();
            stage_done("fifo");

            if (rsx_backend_pump() != 0)
                exit(EXIT_SUCCESS);
            stage_done("pump");
            /* Present on a guest flip. A present on a fixed clock can catch the
             * drain mid-frame and flash a partial one. Before the first flip
             * present freely, so the window is not blank during boot. */
            unsigned fc = cellGcm_flip_request_count();
            if (fc != last_flip) {
                present_guest_frame();
                last_flip = fc;
            } else if (fc == 0) {
                rsx_backend_present();
            }
            stage_done("present");
        }
    }
    return 0;
}

/* ---------------------------------------------------------------------------
 * VFS root
 * -----------------------------------------------------------------------*/
/* Derive the directory holding PS3_GAME from the EBOOT path
 * <root>/PS3_GAME/USRDIR/EBOOT.elf -> <root>. $PS3_VFS_ROOT overrides. */
static char s_vfs_root[1024];

static void derive_vfs_root(const char* eboot)
{
    const char* env = getenv("PS3_VFS_ROOT");
    if (env && *env) { ppu_vfs_root = env; return; }

    strncpy(s_vfs_root, eboot, sizeof s_vfs_root - 1);
    for (char* p = s_vfs_root; *p; p++) if (*p == '\\') *p = '/';
    /* strip EBOOT.elf, USRDIR and PS3_GAME */
    for (int i = 0; i < 3; i++) { char* s = strrchr(s_vfs_root, '/'); if (s) *s = 0; }
    if (!s_vfs_root[0]) strcpy(s_vfs_root, ".");
    ppu_vfs_root = s_vfs_root;
}

/* ---------------------------------------------------------------------------
 * Guest VM
 * -----------------------------------------------------------------------*/
#ifdef _WIN32
/* Demand-paging for the flat VM: reserve the whole 4 GB guest space, which
 * costs no commit, and commit each 64 KB page on first access. Every 32-bit
 * guest offset is then valid, so a garbage guest pointer reads zero instead of
 * killing the process. Faults outside the arena fall through untouched. */
static LONG WINAPI vm_commit_veh(EXCEPTION_POINTERS* ep)
{
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) {
        ULONG_PTR fault = ep->ExceptionRecord->ExceptionInformation[1];
        uintptr_t base  = (uintptr_t)vm_base;
        if (vm_base && fault >= base && fault < base + VM_SIZE) {
            void* page = (void*)(fault & ~(uintptr_t)0xFFFF);
            if (VirtualAlloc(page, 0x10000, MEM_COMMIT, PAGE_READWRITE))
                return EXCEPTION_CONTINUE_EXECUTION;
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

static bool alloc_guest_vm(void)
{
#ifdef _WIN32
    AddVectoredExceptionHandler(1, vm_commit_veh);
    vm_base = (uint8_t*)VirtualAlloc(NULL, VM_SIZE, MEM_RESERVE, PAGE_READWRITE);
    ppu_vm_size = 0;              /* the whole space is backed; no OOB guard needed */
#else
    /* No vectored exception handlers off Windows, so the arena is mapped up
     * front and lazily backed by the OS: only pages the title touches cost
     * anything. It stops below the 0xE0000000 mark, so ppu_vm_size arms the
     * loader's bounds check for what is left.
     *
     * mmap, not calloc: vm_commit() hands vm_base + addr to mprotect, which
     * takes page-aligned addresses only. glibc serves an allocation this big
     * from its own mmap chunk and returns a pointer 16 bytes past the page
     * start, so every commit failed with EINVAL and sys_memory_allocate
     * answered ENOMEM to every call. mmap's base is page-aligned and zeroed. */
    void* p = mmap(NULL, 0xE0000000u, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    vm_base = (p == MAP_FAILED) ? nullptr : (uint8_t*)p;
    ppu_vm_size = 0xE0000000u;
#endif
    return vm_base != nullptr;
}

/* ---------------------------------------------------------------------------
 * Main
 * -----------------------------------------------------------------------*/
static void harness_guest_caller(uint32_t opd, uint64_t a0, uint64_t a1,
                                 uint64_t a2, uint64_t a3, uint64_t a4,
                                 uint64_t a5, uint64_t a6, uint64_t a7)
{
    ppu_guest_call(opd, a0, a1, a2, a3, a4, a5, a6, a7);
}

int k3_prewarm_shaders(bool interactive = false);

// BCUS98234 defaults for shared runtime libraries, before any worker starts.
// Explicit diagnostic overrides still take precedence. Other ports are unaffected.
static void configure_k3_runtime()
{
#ifndef _WIN32
    setenv("PS3_SPURS_PRIORITY", "multi", 0);
    setenv("PS3_SPURS_STACK_MAXCONT", "1", 0);
    setenv("PS3_SPU_ASYNC_LOG", "0", 0);
#ifdef __linux__
    setenv("PS3_SPU_MFC_LOCAL", "1", 0);
    setenv("PS3_K3_GEOMETRY_KERNEL", "1", 0);
    setenv("PS3_K3_SKIN_CONVERT", "1", 0);
    setenv("PS3_K3_DOF_KERNEL", "3", 0);
    setenv("PS3_K3_DOF_BATCH", "1", 0);
    setenv("PS3_K3_DOF_OFFSETS", "1", 0);
    setenv("PS3_K3_MLAA_KERNEL", "1", 0);
    setenv("PS3_K3_BLEND_SIMD", "1", 0);
    // Use constant shuffles only when every live selector byte matches.
    setenv("PS3_K3_UPSAMPLE_FIXED", "1", 0);
    // Private-LS loop in WWS 01184580, compiled only with K3_ZEN3_POST.
    setenv("PS3_K3_POST_5A60", "1", 0);
    setenv("PS3_RSX_PROGRAM_CACHE", "1", 0);
    // The RSX engine checks host AVX2 support and packs short tails scalarly.
    setenv("PS3_RSX_VECTOR_Z16", "1", 0);
    // Pack Z24S8 in double precision and convert complete ARGB rows directly.
    setenv("PS3_RSX_VECTOR_READBACK", "1", 0);
    // Preserve FP16 bit patterns while decoding into Vulkan upload storage.
    setenv("PS3_RSX_VECTOR_FP16", "1", 0);
    setenv("PS3_RSX_DIRECT_TEXTURE_UPLOAD", "1", 0);
    // Warm campaign A/B: reuse staging, batch vertex fetches, verify cached
    // SPU images against their full contents. Each has a "0" reference path.
    setenv("PS3RECOMP_VK_REUSE_READBACK", "1", 0);
    // Record ordered colour snapshots in the current Vulkan draw batch.
    setenv("PS3RECOMP_VK_BATCH_FEEDBACK", "1", 0);
    setenv("PS3_RSX_VERTEX_BATCH", "1", 0);
    setenv("PS3_SPU_IMAGE_CACHE", "1", 0);
#endif
    setenv("GCM_FIFO_PARK_RESYNC", "0", 0);
    setenv("GCM_FIFO_CUSTOM", "1", 0);
    setenv("PS3_RSX_DENSE16", "1", 0);
#ifdef PS3RECOMP_RSX_VULKAN
#ifdef __linux__
    // Retire eligible geometry reports together after both Vulkan lanes finish.
    setenv("PS3_K3_REPORT_BATCH", "1", 0);
#endif
    setenv("PS3RECOMP_VK_DRAW_BATCH", "1", 0);
    setenv("PS3RECOMP_VK_DRAW_BATCH_LIMIT", "32", 0);
    setenv("PS3RECOMP_VK_DRAW_INFLIGHT", "2", 0);
    setenv("PS3RECOMP_VK_R16_COMPUTE", "1", 0);
    setenv("PS3RECOMP_VK_TEXTURE_POOL", "1", 0);
#endif
#endif
}

int main(int argc, char** argv)
{
    if (argc < 2) {
        printf("usage: %s <PPU ELF> | --precompile-shaders\n", argv[0]);
        return 2;
    }
    if (!strcmp(argv[1], "--precompile-shaders"))
        return k3_prewarm_shaders();
    configure_k3_runtime();
    const char* post_wake = getenv("PS3_K3_POST_WAKE");
    if (post_wake && !strcmp(post_wake, "1"))
        post_link_event = CreateEventA(NULL, FALSE, FALSE, NULL);

#ifdef _WIN32
#pragma comment(lib, "winmm.lib")
    /* 1 ms timer resolution. The default granularity is about 15.6 ms, which
     * inflates every shorter wait the title makes and throttles the whole
     * thing. POSIX timers are already fine-grained. */
    timeBeginPeriod(1);
    setvbuf(stdout, NULL, _IONBF, 0);   /* unbuffered: do not lose prints on a kill */
#endif

    printf("=== Project Visari | BCUS98234 1.00 | Linux ===\n");

#if defined(PS3RECOMP_RSX_VULKAN)
    const char* prewarm = getenv("PS3_K3_SHADER_PREWARM");
    const char* guest_programs = getenv("PS3RECOMP_VK_GUEST_PROGRAMS");
    if ((!prewarm || *prewarm == '1') && (!guest_programs || *guest_programs != '0'))
        (void)k3_prewarm_shaders(true);
#endif

    if (!alloc_guest_vm()) {
        fprintf(stderr, "ERROR: could not allocate the guest address space\n");
        return 1;
    }

    uint32_t entry = ppu_load_elf(argv[1]);
    if (!entry) {
        fprintf(stderr, "ERROR: could not load %s\n", argv[1]);
        return 1;
    }

    derive_vfs_root(argv[1]);
    printf("[boot] VFS root: %s\n", ppu_vfs_root);

    /* Real title id, from the game's own PARAM.SFO. */
    {
        static const char* const kSfoLayouts[] = {
            "%s/PS3_GAME/PARAM.SFO",
            "%s/../PARAM.SFO",
            "%s/PARAM.SFO",
        };
        char sfo[1100];
        int found = 0;
        for (size_t i = 0; i < sizeof kSfoLayouts / sizeof kSfoLayouts[0]; i++) {
            snprintf(sfo, sizeof sfo, kSfoLayouts[i], ppu_vfs_root);
            FILE* f = fopen(sfo, "rb");
            if (f) { fclose(f); found = 1; break; }
        }
        if (!found)
            snprintf(sfo, sizeof sfo, "%s/PS3_GAME/PARAM.SFO", ppu_vfs_root);
        cellGame_init_from_paramsfo(sfo);
    }

    ppu_recomp_register();   /* lifted function table -> address map */
    ppu_hle_init();          /* firmware import NID -> HLE handlers */
    ppu_sysprx_register();   /* boot-critical CRT */
    ppu_fs_register();       /* cellFs over the game directory */
    killzone3_register_spurs_queue();
    lv2_init_syscalls();     /* the lv2 syscall table */

    /* Install the guest-callback hook, then start the frame clock. It no-ops
     * until the title registers its vblank and flip handlers during init. */
    g_ps3_guest_caller = harness_guest_caller;
    CreateThread(NULL, 4u * 1024 * 1024, frame_clock, NULL, 0, NULL);

    printf("\n[boot] dispatching entry OPD 0x%08X (stack top 0x%08X)\n\n",
           entry, STACK_TOP);

    int rc = ppu_run(entry, STACK_TOP);
    printf("\n[boot] ppu_run returned %d (entry function unwound)\n", rc);

    /* A title that called sys_process_exit never reaches this line: that path
     * ends in the host exit(). Getting here means the entry function returned
     * instead, so hand back the status the guest published if it published
     * one. Returning a hardcoded 0 would report success for a run that never
     * got anywhere. */
    return g_sys_process_exit_called ? (int)g_sys_process_exit_code : 0;
}
