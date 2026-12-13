"""Differential test of the private-LS 0x5390 loop, including its live-out GPRs."""
from pathlib import Path
import subprocess
import sys
import tempfile

port = Path(__file__).resolve().parents[1]
overlay = port / "generated/policy/k3_post_depth_of_field"
sdk = port / ".local/ps3recomp"
source = (overlay / "spu_recomp.c").read_text()
start = source.index("void k3_post_depth_of_field_spu_func_00005390(")
loop = source[start:source.index("\n}", start) + 2]
for pc in ("5248", "5558", "5570"):
    start = source.index("void k3_post_depth_of_field_spu_func_0000"+pc+"(")
    end = source.index("\n}", start)
    if pc != "5248":
        end = source.index("\n", source.index("ctx->pc = 0x5248;", start))
        loop += "\n"+source[start:end]+"\n}\n"
    else:
        loop += "\n"+source[start:end+2].replace("dof_batch(ctx);", "")
test = r'''
#include "spu_recomp.h"
#include "spu_helpers.h"
#define K3_DOF_KERNEL
#include "../k3_post_upsample/upsample.h"
#include "dof_avx2.h"
#include <assert.h>
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
int g_spu_ls_watch_n;
void spu_ls_watch_slow(uint32_t a, int b, const uint8_t* c, uint32_t d, uint32_t e) { abort(); }
''' + loop + r'''
static unsigned seed = 0x2390;
static unsigned rnd(void) {
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    return seed;
}
int main(int argc, char** argv) {
    setenv("PS3_K3_DOF_KERNEL", "1", 1);
    assert(dof_kernel_mask() == 1);
    static spu_context ctx;
    ctx.ls = ctx.ls_store;
    g_spu_ls_probe = 0;
    dof_mode = 2;
    for (int t = 0; t < 250000; ++t) {
        u128 x, est;
        for (int j = 0; j < 4; ++j) {
            x._u32[j] = rnd();
            est._u32[j] = rnd();
        }
        dof_fi(x, est);
        dof_fi(x, spu_frest(x));
    }
    puts("2000000 FI lanes checked");
    for (int t = 0; t < 4096; ++t) {
        if (!(t % 64)) for (unsigned i = 0; i < SPU_LS_SIZE; i += 4) {
            uint32_t w = __builtin_bswap32(rnd() % 0x78000001u);
            memcpy(ctx.ls + i, &w, 4);
        }
        for (int i = 0; i < 128; ++i) for (int j = 0; j < 4; ++j)
            ctx.gpr[i]._u32[j] = rnd() % 0x78000001u;
        ctx.gpr[45]._u32[0] = 36;
        ctx.gpr[4]._u32[0] = rnd();
        ctx.gpr[67]._u32[0] = rnd();
        ctx.gpr[46]._u32[0] = rnd();
        if (t & 1) ctx.gpr[41]._u32[0] = 1;
        u128 orig[128];
        memcpy(orig, ctx.gpr, sizeof orig);
        unsigned csr = _mm_getcsr();
        assert(dof_prefix(&ctx));
        assert(_mm_getcsr() == csr);
        memcpy(ctx.gpr, orig, sizeof orig);
        dof_verify(&ctx);
        assert(ctx.pc == 0x5570 && g_spu_trampoline_fn == k3_post_depth_of_field_spu_func_00005570);
        memcpy(ctx.gpr, orig, sizeof orig);
        ctx.gpr[41]._u32[0] = (t & 1) ? 0x80000000u : 0x7f800001u;
        memcpy(orig, ctx.gpr, sizeof orig);
        assert(!dof_prefix(&ctx) && !memcmp(orig, ctx.gpr, sizeof orig));
    }
    puts("4096 SIMD and 4096 fallback checks passed");
    static spu_context ref;
    const unsigned row_seed = seed;
    const unsigned shifts[] = {0, 1, 8};
    for (unsigned pass = 0; pass < 3; ++pass) {
    const unsigned shift = dof_radius_shift = shifts[pass];
    for (unsigned k = 0; k < 256; ++k) {
        u128 radius = spu_splat_u32(k);
        dof_adjust_radius(&radius);
        for (int lane = 0; lane < 4; ++lane)
            assert(radius._u32[lane] == k >> shift);
    }
    seed = row_seed;
    unsigned used = 0;
    for (unsigned t=0;t<1024+argc-1;t++) {
        if (!(t%16)) for (unsigned i=0;i<SPU_LS_SIZE;i+=4) {
            uint32_t value = __builtin_bswap32(rnd()%0x76000000u);
            memcpy(ctx.ls+i,&value,4);
        }
        for (int i=0;i<128;i++) for (int j=0;j<4;j++) ctx.gpr[i]._u32[j]=rnd();
        unsigned n = 2+rnd()%28;
        ctx.gpr[11]._u32[0]=4*n;
        ctx.gpr[4]._u32[0]=0x10000;
        ctx.gpr[10]._u32[0]=t%7 ? 0x20000 : 0x10010;
        ctx.gpr[12]._u32[0]=0x30000;
        ctx.gpr[9]._u32[0]=0x5bd0;
        ctx.gpr[7]._u32[0]=0x5e10;
        for (unsigned i=0;i<64*n;i+=4) {
            uint32_t value = __builtin_bswap32(rnd()%0x60000000u);
            memcpy(ctx.ls+0x10000+i,&value,4);
        }
        if (t&1) {
            ctx.gpr[42]=spu_ila(16);
            ctx.gpr[38]=spu_ila(1024);
            ctx.gpr[37]=spu_ila(0);
        }
        for (unsigned i=0;i<n;i++)
            ctx.ls[0x30000+16*i]=1+rnd()%255;
        if (t%3==0) memset(ctx.ls+0x30000,0,16);
        if (t%5==0) memset(ctx.ls+0x30000+16*(n-2),0,32);
        if (t%11==0) ctx.ls[0x10040]=0xff;
        if (t%8==0) {
            memset(ctx.ls+0x30000,0,n*16);
            for (unsigned i=0;i<n*64;i++) ctx.ls[0x10000+i]=rnd();
        }
        if (t%17==0) ctx.gpr[10]._u32[0]=0x30000;
        if (t%4==1) {
            memset(ctx.ls+0x30000,75,n*16);
            ctx.ls[0x30000+(n/2)*16+12]=76;
            if (t%13==0) ctx.gpr[9]._u32[0]=ctx.gpr[10]._u32[0];
        }
        if (t>=1024) {
            FILE* f = fopen(argv[t-1023],"rb");
            assert(f && fread(ctx.gpr,1,sizeof ctx.gpr,f)==sizeof ctx.gpr);
            assert(fread(ctx.ls,1,SPU_LS_SIZE,f)==SPU_LS_SIZE && fgetc(f)==EOF);
            fclose(f);
            assert(ctx.gpr[11]._u32[0] && !(ctx.gpr[11]._u32[0]%4));
        }
        memcpy(&ref,&ctx,sizeof ctx);
        const unsigned total=ctx.gpr[11]._u32[0]/4;
        ref.ls=ref.ls_store;
        for (int mode=0;mode<2;mode++) {
            spu_context* p=mode ? &ctx : &ref;
            dof_mode=mode;
            if (mode) {
                unsigned count=dof_quads(p);
                if (t>=1024) printf("%s: %u/%u quads batched\n",argv[t-1023],count,total);
                else used+=count;
            }
            g_spu_trampoline_fn=k3_post_depth_of_field_spu_func_00005248;
            while(g_spu_trampoline_fn) {
                void (*f)(spu_context*)=g_spu_trampoline_fn;
                g_spu_trampoline_fn=NULL;
                f(p);
            }
        }
        assert(ctx.pc==ref.pc);
        assert(!memcmp(ctx.gpr,ref.gpr,sizeof ctx.gpr));
        assert(!memcmp(ctx.ls,ref.ls,SPU_LS_SIZE));
        if (t >= 1024 && shift == 8) {
            unsigned bytes = total * 64;
            unsigned src = ctx.gpr[4]._u32[0] - bytes;
            unsigned dst = ctx.gpr[10]._u32[0] - bytes;
            assert(src <= SPU_LS_SIZE-bytes && dst <= SPU_LS_SIZE-bytes);
            for (unsigned i = 0; i < bytes; i += 16) {
                u128 pixel = spu_ls_read128(&ctx, src+i);
                u128 expected = spu_fa(pixel, spu_splat_u32(0));
                u128 actual = spu_ls_read128(&ctx, dst+i);
                assert(!memcmp(&expected,&actual,sizeof actual));
            }
        }
    }
    printf("DoF %u%%: 1024 complete gather rows passed, %u batched quads\n",
           100u >> dof_radius_shift, used);
    assert(used>8000);
    }
}
'''
with tempfile.TemporaryDirectory(dir=port / "build") as tmp:
    exe = Path(tmp) / "dof-test"
    inc = Path(tmp) / "dof.inc"
    subprocess.run([sys.executable, overlay.parent / "k3_post_upsample/kernel.py",
                    overlay / "spu_recomp.c", inc], check=True)
    subprocess.run(["clang", "-x", "c", "-std=gnu17", "-O2", "-march=znver3",
                    f'-DK3_POST_KERNEL="{inc}"',
                    "-ffp-contract=off", "-fwrapv", "-I", overlay, "-I", sdk / "runtime/spu",
                    "-I", sdk / "include", "-", "-o", exe, "-lm"], input=test, text=True, check=True)
    subprocess.run([exe, *sys.argv[1:]], check=True, timeout=60)
