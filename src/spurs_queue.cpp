#include "ppu_recomp.h"
#include "cellSpurs.h"
#include "spu_coherency.h"
#include "spu_workload.h"
#include "win32_compat.h"

#include <cstring>
#include <mutex>

extern "C" void ps3_hle_register_ctx(uint32_t nid, const char* name,
                                    void (*handler)(ppu_context*));
extern "C" void spu_taskset_signal_task(uint32_t taskset, uint32_t task_id);

namespace {
constexpr uint32_t queue_line_size = 128;
constexpr uint32_t released_read_index = 0x00;
constexpr uint32_t reserved_read_index = 0x06;
constexpr uint32_t committed_write_index = 0x08;
constexpr uint32_t reserved_write_index = 0x0e;
constexpr uint32_t item_size = 0x10;
constexpr uint32_t item_count = 0x14;
constexpr uint32_t item_buffer = 0x18;
constexpr uint32_t direction_offset = 0x24;
constexpr uint32_t any_to_any = 3;

struct InflateConsumer {
    uint32_t queue;
    uint32_t taskset;
    uint32_t task_id;
};

std::mutex consumer_mutex;
InflateConsumer inflate_consumer{};

bool guest_range(uint32_t address, uint64_t size)
{
    const uint64_t limit = ppu_vm_size ? ppu_vm_size : 0x100000000ULL;
    return address >= 0x10000 && static_cast<uint64_t>(address) + size <= limit;
}

void unset_taskset_exception(ppu_context* ctx)
{
    // spurs_taskset.h includes the SDK's incompatible PPU context definition.
    constexpr uint32_t CSTS_WID = 0x74, CSTS_EXC_HANDLER = 0x1880,
                       CSTS_EXC_HANDLER_ARG = 0x1888, CSTS_STRUCT_END = 0x1900;
    const uint32_t ea = ctx->gpr[3];
    // Taskset ABI error values match spurs_create_taskset in the SDK.
    if (!ea) ctx->gpr[3] = 0x80410911u;
    else if (ea & 127) ctx->gpr[3] = 0x80410910u;
    else if (!guest_range(ea, CSTS_STRUCT_END)) ctx->gpr[3] = 0x8041090Du;
    else if (vm_read32(ea + CSTS_WID) >= 16) ctx->gpr[3] = 0x80410902u;
    else {
        spu_lockline_lock();
        vm_write64(ea + CSTS_EXC_HANDLER, 0);
        vm_write64(ea + CSTS_EXC_HANDLER_ARG, 0);
        spu_coh_notify_write(ea + CSTS_EXC_HANDLER);
        spu_lockline_unlock();
        ctx->gpr[3] = CELL_OK;
    }
}

void init_queue(ppu_context* ctx)
{
    const uint32_t queue = ctx->gpr[4];
    const uint32_t buffer = ctx->gpr[5];
    const uint32_t size = ctx->gpr[6];
    const uint32_t depth = ctx->gpr[7];
    const uint32_t direction = ctx->gpr[8];
    if (!guest_range(queue, queue_line_size) ||
        !guest_range(buffer, uint64_t{size} * depth) || depth > 0x7fff) {
        ctx->gpr[3] = CELL_SPURS_TASK_ERROR_INVAL;
        return;
    }

    const s32 result = _cellSpursLFQueueInitialize(ctx->gpr[3], queue, buffer,
                                                   size, depth, direction);
    if (result == CELL_OK && direction == any_to_any) {
        vm_write32(queue + 0x0c, 0);
        vm_write64(queue + item_buffer, uint64_t{buffer} | 1);
        vm_write16(queue + 0x20, 0xffff);
        vm_write32(queue + direction_offset, direction);
        vm_write32(queue + 0x28, 0xffffffff);
        vm_write32(queue + 0x2c, 2);
        vm_write16(queue + 0x30, 0xffff);
        vm_write16(queue + 0x50, 0xffff);
    }
    ctx->gpr[3] = result;
}

void create_task(ppu_context* ctx)
{
    const uint32_t taskset = ctx->gpr[3];
    const uint32_t id_out = ctx->gpr[4];
    const uint32_t image = ctx->gpr[5];
    const uint32_t args = ctx->gpr[9];
    constexpr uint32_t inflate_size = 36324;
    const bool is_inflate = guest_range(image, inflate_size) && guest_range(args, 16) &&
        spu_workload_fingerprint(vm_base + image, inflate_size) == 0x089D7CA6345D885FULL;
    const uint32_t queue = is_inflate ? vm_read32(args) & ~127u : 0;
    const s32 result = cellSpursCreateTask(reinterpret_cast<CellSpursTaskset*>(uintptr_t{taskset}),
        reinterpret_cast<CellSpursTaskId*>(uintptr_t{id_out}), reinterpret_cast<void*>(uintptr_t{image}),
        reinterpret_cast<void*>(static_cast<uintptr_t>(ctx->gpr[6])),
        ctx->gpr[7], ctx->gpr[8], args);
    if (result == CELL_OK && queue) {
        const std::lock_guard guard(consumer_mutex);
        inflate_consumer = {queue, taskset, vm_read32(id_out)};
    }
    ctx->gpr[3] = result;
}

uint16_t read_counter(uint32_t address)
{
    const uint8_t* value = vm_base + address;
    return static_cast<uint16_t>((value[0] << 8) | value[1]);
}

int inflate_work_ready(uint32_t taskset, uint32_t task_id)
{
    uint32_t queue;
    {
        const std::lock_guard guard(consumer_mutex);
        if (!inflate_consumer.queue || taskset != inflate_consumer.taskset ||
            task_id != inflate_consumer.task_id)
            return 0;
        queue = inflate_consumer.queue;
    }
    // The guest can publish a queue entry while the consumer is entering its
    // wait. Keep the wait tied to the committed ring, as well as the task bit.
    spu_lockline_lock();
    const bool ready = read_counter(queue + reserved_read_index) !=
                       read_counter(queue + committed_write_index);
    spu_lockline_unlock();
    return ready;
}

void write_counter(uint32_t address, uint16_t value)
{
    vm_base[address] = static_cast<uint8_t>(value >> 8);
    vm_base[address + 1] = static_cast<uint8_t>(value);
}

void push_queue(ppu_context* ctx)
{
    const uint32_t queue = ctx->gpr[3];
    const uint32_t source = ctx->gpr[4];
    const bool blocking = ctx->gpr[5] != 0;
    InflateConsumer consumer;
    {
        const std::lock_guard guard(consumer_mutex);
        consumer = inflate_consumer;
    }
    if (!consumer.queue || queue != consumer.queue) {
        ctx->gpr[3] = CELL_SPURS_TASK_ERROR_NOSYS;
        return;
    }

    const uint32_t size = vm_read32(queue + item_size);
    const uint32_t depth = vm_read32(queue + item_count);
    const uint32_t buffer = static_cast<uint32_t>(vm_read64(queue + item_buffer)) & ~1u;
    if (!depth || !size || !guest_range(source, size) ||
        !guest_range(buffer, uint64_t{size} * depth)) {
        ctx->gpr[3] = CELL_SPURS_TASK_ERROR_INVAL;
        return;
    }

    const uint32_t ring = depth * 2;
    for (;;) {
        spu_lockline_lock();
        const uint32_t read = read_counter(queue + released_read_index);
        const uint32_t write = read_counter(queue + reserved_write_index);
        if (read >= ring || write >= ring) {
            spu_lockline_unlock();
            ctx->gpr[3] = CELL_SPURS_TASK_ERROR_STAT;
            return;
        }
        if ((write + ring - read) % ring < depth) {
            const uint32_t slot = buffer + (write % depth) * size;
            std::memcpy(vm_base + slot, vm_base + source, size);
            const auto next = static_cast<uint16_t>((write + 1) % ring);
            write_counter(queue + reserved_write_index, next);
            write_counter(queue + committed_write_index, next);
            spu_coh_notify_write(queue);
            spu_lockline_unlock();
            spu_taskset_signal_task(consumer.taskset, consumer.task_id);
            ctx->gpr[3] = CELL_OK;
            return;
        }
        spu_lockline_unlock();
        if (!blocking) {
            ctx->gpr[3] = CELL_SPURS_TASK_ERROR_AGAIN;
            return;
        }
        Sleep(1);
    }
}
}

extern "C" void killzone3_register_spurs_queue(void)
{
    spu_taskset_work_ready = inflate_work_ready;
    ps3_hle_register_ctx(0x94034C95, "cellSpursTasksetUnsetExceptionEventHandler",
                         unset_taskset_exception);
    ps3_hle_register_ctx(0x011EE38B, "_cellSpursLFQueueInitialize", init_queue);
    ps3_hle_register_ctx(0xBEB600AC, "cellSpursCreateTask", create_task);
    ps3_hle_register_ctx(0x8A85674D, "_cellSpursLFQueuePushBody", push_queue);
}
