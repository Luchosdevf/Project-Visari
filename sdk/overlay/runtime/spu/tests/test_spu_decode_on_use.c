/* Build twice: expose one step of the legacy decoder, then link it to
 * a driver containing the real decode-on-use interpreter. */
#ifndef SPU_DECODE_ON_USE
#define g_spu_pending_evt ref_pending_evt
#define g_spu_pending_evt_valid ref_pending_evt_valid
#define g_spu_interp_last_pc ref_last_pc
#define g_spu_interp_steps ref_steps
#define spu_trace_call ref_trace_call
#define spu_trace_dump ref_trace_dump
#define spu_dispatch ref_dispatch
#define spu_interp_run ref_run
#define spu_interp_run_until ref_run_until
#define spu_interp_run_job ref_run_job
#endif
#include "../spu_interp.c"

#ifndef SPU_DECODE_ON_USE
int ref_step(spu_context* c) { return spu_step(c); }
#else
/* Share the no-service fixture with the assembled program smoke test. */
#define main assembled_program
#include "spu_interp_selftest.c"
#undef main
extern int ref_step(spu_context*);

static uint32_t rand_word(void)
{
    static uint32_t x = 0x45482316;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return x;
}

int main(void)
{
    static spu_context ref, fast;
    spu_context_init(&ref, 0);
    spu_context_init(&fast, 0);
    for (unsigned i = 0; i < SPU_LS_SIZE; i++)
        ref.ls[i] = fast.ls[i] = (uint8_t)rand_word();
    unsigned checked = 0, executed = 0;
    for (uint32_t prefix = 0; prefix < 2048; ++prefix) {
        for (unsigned k = 0; k < 1024; ++k) {
            const uint32_t low = k == 0 ? 0 : k == 1 ? 0x1fffffu : rand_word() & 0x1fffffu;
            const uint32_t word = (prefix << 21) | low;
            const uint32_t pc = k == 0 ? 0 : k == 1 ? 0x3fffcu : rand_word() & 0x3fffcu;
            spu_ins eager, lazy;
            spu_decode1(word, pc, &eager);
            spu_decode_registers(word, &lazy);
            lazy = spu_decode_lazy(word, pc, lazy);
            assert(eager.op == lazy.op && eager.imm == lazy.imm && eager.tgt == lazy.tgt);
            ++checked;
            if (k >= 32 || eager.op == SPU_word) continue;
            for (unsigned r = 0; r < 128; ++r)
                for (unsigned lane = 0; lane < 4; ++lane)
                    ref.gpr[r]._u32[lane] = k == 0 ? 0 : rand_word();
            memcpy(fast.gpr, ref.gpr, sizeof ref.gpr);
            ref.pc = fast.pc = pc;
            ref.status = fast.status = SPU_STATUS_RUNNING;
            ref.stop_code = fast.stop_code = 0;
            for (unsigned j = 0; j < 4; ++j)
                ref.ls[pc+j] = fast.ls[pc+j] = (uint8_t)(word >> (24 - j*8));
            int a = ref_step(&ref), b = spu_step(&fast);
            if (a != b || ref.pc != fast.pc || ref.status != fast.status ||
                ref.stop_code != fast.stop_code || ref.int_enable != fast.int_enable ||
                memcmp(ref.gpr, fast.gpr, sizeof ref.gpr) ||
                memcmp(ref.ls, fast.ls, SPU_LS_SIZE)) {
                fprintf(stderr, "Mismatch %s word=%08x pc=%05x trial=%u\n",
                        spu_op_name[eager.op], word, pc, k);
                return 1;
            }
            ++executed;
        }
    }
    printf("PASS: %u operand pairs, %u instruction pairs (PC, status, GPR, LS)\n",
           checked, executed);
    return 0;
}
#endif
