// The title switches PPU stacks and returns through a saved LR. Each live
// guest stack needs a corresponding native stack for its lifted call frames.
#include "ppu_recomp.h"
#include "ps3emu/ps3_ftrace.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <sys/mman.h>
#include <unistd.h>
#include <unordered_map>
#include <ucontext.h>

extern "C" void ps3_indirect_call_to(ppu_context*, uint32_t);
extern "C" int* ps3_ppu_dispatch_depth_slot();
extern "C" int* ps3_ppu_vcall_sp_slot();
extern "C" uint32_t* ps3_ppu_vcall_stack();
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);

void k3_guest_run_fibers(ppu_context*);
void k3_guest_yield_fiber(ppu_context*);
void k3_guest_finish_fiber(ppu_context*);
void k3_guest_restore_fiber(ppu_context*);
void k3_guest_enter_fiber(ppu_context*);

namespace {
constexpr size_t stack_size = 8 * 1024 * 1024;
constexpr uint32_t current_job = 0x280;
constexpr uint32_t job_saved_context = 0x10;
struct StackDeleter {
    size_t guard = 0;
    void operator()(void* ptr) const noexcept {
        if (guard) munmap(static_cast<char*>(ptr) - guard, stack_size + 2 * guard);
        else std::free(ptr);
    }
};
using HostStack = std::unique_ptr<void, StackDeleter>;

HostStack allocate_stack()
{
    static const bool guarded = [] {
        const char* option = std::getenv("PS3_K3_GUARD_FIBERS");
        return option && !std::strcmp(option, "1");
    }();
    if (!guarded) return HostStack(std::malloc(stack_size));
    // Keep the full usable stack. Fault at the first page beyond either end
    // instead of allowing a stack overrun to overwrite allocator metadata.
    const long page = sysconf(_SC_PAGESIZE);
    if (page <= 0 || stack_size % page) return {};
    const size_t guard = static_cast<size_t>(page);
    const size_t length = stack_size + 2 * guard;
    void* base = mmap(nullptr, length, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) return {};
    HostStack stack(static_cast<char*>(base) + guard, StackDeleter{guard});
    if (mprotect(stack.get(), stack_size, PROT_READ | PROT_WRITE)) return {};
    static const bool logged = std::fprintf(stderr,
        "[ppu-fiber] guarded stacks: %zu usable bytes, %zu guard bytes per end\n",
        stack_size, guard) > 0;
    (void)logged;
    return stack;
}

struct ResumeGuest {};

struct Fiber {
    ucontext_t native{};
    HostStack stack;
    ppu_context* ppu = nullptr;
    uint32_t entry = 0;
    int depth = 0;
    int vcall_count = 0;
    bool finished = false;
    std::array<uint32_t, 128> vcalls{};
    void (*trampoline)(void*) = nullptr;
};

struct Scheduler;
thread_local Scheduler* current_scheduler = nullptr;

struct Scheduler {
    Scheduler* previous = current_scheduler;
    uint32_t root_guest_context;
    Fiber root;
    Fiber* active = &root;
    std::unordered_map<uint32_t, std::unique_ptr<Fiber>> fibers;
    std::unique_ptr<Fiber> retired;

    explicit Scheduler(uint32_t guest_context) : root_guest_context(guest_context)
    {
        current_scheduler = this;
    }

    ~Scheduler() { current_scheduler = previous; }
};

[[noreturn]] void fiber_error(const char* message, uint32_t ea)
{
    std::fprintf(stderr, "[ppu-fiber] %s (guest EA 0x%08X)\n", message, ea);
    std::abort();
}

void fiber_main()
{
    Scheduler& scheduler = *current_scheduler;
    scheduler.retired.reset();
    Fiber& fiber = *scheduler.active;
    ps3_indirect_call_to(fiber.ppu, fiber.entry);
    fiber_error("fiber entry returned without switching to the scheduler", fiber.entry);
}

[[noreturn]] void switch_fiber(Scheduler& scheduler, Fiber& next)
{
    Fiber& old = *scheduler.active;
    if (&old != &next) {
        old.depth = *ps3_ppu_dispatch_depth_slot();
        old.vcall_count = *ps3_ppu_vcall_sp_slot();
        std::memcpy(old.vcalls.data(), ps3_ppu_vcall_stack(), sizeof(old.vcalls));
        old.trampoline = g_trampoline_fn;

        *ps3_ppu_dispatch_depth_slot() = next.depth;
        *ps3_ppu_vcall_sp_slot() = next.vcall_count;
        std::memcpy(ps3_ppu_vcall_stack(), next.vcalls.data(), sizeof(next.vcalls));
        g_trampoline_fn = next.trampoline;
        scheduler.active = &next;
        if (swapcontext(&old.native, &next.native) != 0)
            fiber_error("could not switch native fiber stacks", next.entry);
        scheduler.retired.reset();
    }
    // Drop the scheduler's lifted call frames on this stack and continue at
    // the native call site that corresponds to the restored guest LR.
    throw ResumeGuest{};
}
}

void func_000C3A54(ppu_context* ctx)
{
    Scheduler scheduler(static_cast<uint32_t>(ctx->gpr[3]));
    try {
        k3_guest_run_fibers(ctx);
    } catch (const ResumeGuest&) {
        // The guest restored the original stack and the caller's LR.
    }
}

void func_000C3A68(ppu_context* ctx)
{
    // Capture the arguments before the guest saves this stack. The span
    // includes time spent running other fibers, not just counter polling.
    static const bool trace = [] {
        const char* opt = std::getenv("PS3_K3_TRACE_FIBERS");
        return opt && !std::strcmp(opt, "1");
    }();
    const auto start = trace ? ps3_ft_now() : 0;
    const uint32_t caller = ctx->lr, scheduler = ctx->gpr[3], counter = ctx->gpr[4];
    try {
        k3_guest_yield_fiber(ctx);
    } catch (const ResumeGuest&) {
        // Continue above the yield with the state restored by the guest.
        if (trace)
            ps3_ft_span(PS3_FT_FIBER_YIELD, caller, scheduler, counter, start, ps3_ft_now());
    }
}

void func_000C3BAC(ppu_context* ctx)
{
    const auto saved = static_cast<uint32_t>(ctx->gpr[3]);
    k3_guest_restore_fiber(ctx);
    if (!current_scheduler) fiber_error("restored a fiber outside its scheduler", saved);
    Scheduler& scheduler = *current_scheduler;
    if (saved == scheduler.root_guest_context) switch_fiber(scheduler, scheduler.root);
    auto fiber = scheduler.fibers.find(saved);
    if (fiber == scheduler.fibers.end() || fiber->second->finished)
        fiber_error("unknown or finished saved fiber", saved);
    switch_fiber(scheduler, *fiber->second);
}

void func_000C39BC(ppu_context* ctx)
{
    if (current_scheduler && current_scheduler->active != &current_scheduler->root)
        current_scheduler->active->finished = true;
    k3_guest_finish_fiber(ctx);
}

void func_000C3CC4(ppu_context* ctx)
{
    const auto guest_scheduler = static_cast<uint32_t>(ctx->gpr[4]);
    const uint32_t record = vm_read32(guest_scheduler + current_job);
    const uint32_t saved = vm_read32(record + job_saved_context);
    k3_guest_enter_fiber(ctx);
    if (!current_scheduler || !saved) fiber_error("new job has no saved-context slot", saved);
    Scheduler& scheduler = *current_scheduler;
    auto& fiber = scheduler.fibers[saved];
    if (fiber && !fiber->finished) fiber_error("reused a live fiber slot", saved);
    if (fiber.get() == scheduler.active) scheduler.retired = std::move(fiber);
    fiber = std::make_unique<Fiber>();
    fiber->ppu = ctx;
    fiber->entry = static_cast<uint32_t>(ctx->lr);
    fiber->stack = allocate_stack();
    if (!fiber->stack || getcontext(&fiber->native) != 0)
        fiber_error("could not allocate a native fiber stack", saved);
    fiber->native.uc_stack.ss_sp = fiber->stack.get();
    fiber->native.uc_stack.ss_size = stack_size;
    fiber->native.uc_link = nullptr;
    makecontext(&fiber->native, fiber_main, 0);
    switch_fiber(scheduler, *fiber);
}
