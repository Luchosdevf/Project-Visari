"""Real RADV queue vs lifted 4B88, including final registers and all LS bytes."""
from pathlib import Path
import subprocess as sp
import sys, tempfile, shlex

port = Path(__file__).resolve().parents[1]
sdk = port / ".local/ps3recomp"
overlay = port / "generated/policy/k3_post_upsample"
host = Path(sys.argv[1]).resolve()
fixtures = Path(sys.argv[2]).resolve()
source = (overlay / "spu_recomp.c").read_text()
test = r'''
#include "spu_recomp.h"
#include "spu_helpers.h"
#include "upsample.h"
#include "tile.h"
#include <assert.h>
#include <time.h>
uint8_t* vm_base;
int rsx_vulkan_backend_init(unsigned,unsigned,const char*);
void rsx_vulkan_backend_shutdown(void);
void k3_post_upsample_spu_func_000058A0(spu_context* ctx) { abort(); }
static unsigned dispatched, blends[2];
'''
for pc in ("4DD0","4F40","52C0", "5590", "4B88"):
    start = source.index(f"void k3_post_upsample_spu_func_0000{pc}(")
    body = source[start:source.index("\n}", start)+2]
    if pc in ("4DD0","4F40"):
        test += "\n".join(line for line in body.splitlines() if "up_blend_prefix" not in line).replace(
            "k3_post_upsample_spu_func_0000"+pc,"ref_"+pc) + "\n"
        body = body.replace(f"0000{pc})) return;",f"0000{pc})) {{ blends[{int(pc=='4DD0')}]++; return; }}")
    if pc == "4B88":
        test += body.replace("tile_begin(ctx)", "(tile_check){0}").replace(
            "k3_post_upsample_spu_func_00004B88", "reference")
        body = body.replace("tile_begin(ctx);", "tile_begin(ctx); dispatched += ctx->gpr[81]._u32[0] + ctx->gpr[91]._u32[0] > 0;")
    test += body + "\n"
test += r'''
static spu_context init, cpu, gpu;
static void check_snapshot(void) {
    static unsigned char frame[720][5120], packed[96+400][SCENE_BLOCK];
    size_t bytes = 0;
    setenv("PS3_K3_SCENE_COMPUTE","1",1);
    init.ls = init.ls_store;
    for (int pass=0;pass<3;pass++) {
        for (unsigned n=0;n<96;++n) {
            unsigned block = (n*37)%96, y=block/8*60, x=block%8*640;
            if (!pass && block == 47) continue;
            unsigned desc = init.gpr[86]._u32[0];
            spu_ls_write32(&init, desc+16, SCENE_BASE+y*5120+x);
            spu_ls_write32(&init, desc+24, 5120u<<16);
            assert(scene_index(&init)==(int)block);
            memset(init.ls+106864-368,block,SCENE_BLOCK);
            memset(init.ls+24576,block,60*640);
            for (unsigned j=0; j<60; ++j) memset(frame[y+j]+x,block,640);
            scene_publish(&init,block,106864,24576);
        }
        if (pass==1) frame[427][3229]^=1;
        const uint32_t* code=k3_scene_snapshot(frame,packed,&bytes);
        assert(!!code==(pass==2));
        if (code) {
            assert(bytes==sizeof k3_scene_spv);
            for (int i=0;i<96;i++) for (int j=0;j<SCENE_BLOCK;j++) assert(packed[i][j]==i);
            assert(!k3_scene_snapshot(frame,packed,&bytes));
        }
    }
}
static double run(spu_context* c, void (*fn)(spu_context*)) {
    memcpy(c, &init, sizeof init);
    c->ls = c->ls_store;
    struct timespec a,b;
    clock_gettime(CLOCK_MONOTONIC,&a);
    fn(c);
    clock_gettime(CLOCK_MONOTONIC,&b);
    return (b.tv_sec-a.tv_sec)*1e6+(b.tv_nsec-a.tv_nsec)*1e-3;
}
int main(int argc, char** argv) {
    setenv("PS3_K3_BLEND_SIMD","1",1);
    if (!getenv("PS3_K3_UPSAMPLE_TILE")) setenv("PS3_K3_UPSAMPLE_VK","1",1);
    assert(!rsx_vulkan_backend_init(128,128,"tile"));
    g_spu_ls_watch_n = g_spu_ls_probe = g_spu_smc_watch = 0;
    for(int f=1; f<argc; ++f) {
        FILE* file = fopen(argv[f],"rb");
        assert(file && fread(init.gpr,sizeof init.gpr,1,file)==1);
        assert(fread(init.ls_store,sizeof init.ls_store,1,file)==1);
        fclose(file);
        init.host_depth = 1;
        init.gpr[1] = spu_ai(init.gpr[1],240);
        init.gpr[3] = init.gpr[86];
        init.gpr[5] = spu_ila(f==1 ? 106864 : 34048);
        init.gpr[8] = init.gpr[92];
        double a=0,b=0;
        for(int n=0;n<101;++n) {
            if(n) for(int i=0x6000;i<0x3e000;i++) init.ls_store[i]=rand();
            double t=run(&cpu,reference), u=run(&gpu,k3_post_upsample_spu_func_00004B88);
            if(n) { a+=t; b+=u; }
            for(int i=0;i<SPU_LS_SIZE;i++) if(cpu.ls[i]!=gpu.ls[i]) {
                fprintf(stderr,"%s n=%d LS %x ref=%u gpu=%u\n",argv[f],n,i,cpu.ls[i],gpu.ls[i]);
                return 1;
            }
            assert(!memcmp(cpu.gpr,gpu.gpr,sizeof cpu.gpr) && cpu.pc==gpu.pc);
        }
        printf("%s dispatched=%u reference %.2f tile %.2f us\n",argv[f],dispatched,a/100,b/100);
        assert(dispatched==101);
        dispatched=0;
        // Unexpected mask, overlapping input/output and active LS probe
        // must all select the original implementation.
        for (int k=0; k<3; ++k) {
            int mask = f==1 ? 0x5a80 : 0x5ad0;
            if (k==0) init.ls_store[mask] ^= 1;
            if (k==1) init.gpr[8] = init.gpr[5];
            if (k==2) g_spu_smc_watch = 1;
            run(&cpu,reference);
            run(&gpu,k3_post_upsample_spu_func_00004B88);
            assert(!dispatched && !memcmp(cpu.gpr,gpu.gpr,sizeof cpu.gpr));
            assert(!memcmp(cpu.ls,gpu.ls,SPU_LS_SIZE));
            if (k==0) init.ls_store[mask] ^= 1;
            init.gpr[8] = init.gpr[92];
            g_spu_smc_watch = 0;
        }
        if (f==1) {
            check_snapshot();
            for (int n=0;n<512;n++) {
                for (int i=0;i<128;i++) for(int j=0;j<4;j++) init.gpr[i]._u32[j]=rand();
                if (!(n%16)) for (int i=0x6000;i<0x30000;i++) init.ls_store[i]=rand();
                init.gpr[3]._u32[0]=0x6000;
                init.gpr[4]._u32[0]=n%17 ? 0x20000 : 0x6010;
                init.gpr[5]._u32[0]=n<2 ? 9600 : 16+8*(rand()%1024);
                if(n%19==0) init.ls_store[0x5aa0]^=1;
                run(&cpu,n&1 ? ref_4DD0 : ref_4F40);
                run(&gpu,n&1 ? k3_post_upsample_spu_func_00004DD0 : k3_post_upsample_spu_func_00004F40);
                if(n%19==0) init.ls_store[0x5aa0]^=1;
                assert(!memcmp(cpu.gpr,gpu.gpr,sizeof cpu.gpr) && cpu.pc==gpu.pc);
                assert(!memcmp(cpu.ls,gpu.ls,SPU_LS_SIZE));
            }
            assert(blends[0]>200 && blends[1]>200);
            printf("512 blend GPR/LS checks passed, %u additive and %u alpha SIMD\n",blends[0],blends[1]);
        }
    }
    rsx_vulkan_backend_shutdown();
}
'''
with tempfile.TemporaryDirectory(dir=port/"build") as d:
    obj, exe = Path(d)/"tile.o", Path(d)/"tile"
    sp.run(["clang","-x","c","-O2","-march=znver3","-fwrapv","-DK3_TILE_COMPUTE","-DK3_SCENE_COMPUTE",
            "-DK3_UPSAMPLE_SIMD","-I",overlay,"-I",port/"build","-I",sdk/"runtime/spu",
            "-I",sdk/"include","-c","-","-o",obj],input=test,text=True,check=True)
    cmd = sp.check_output(["ninja","-t","commands","ps3recomp_host"],cwd=host,text=True).splitlines()[-1]
    libs = shlex.split(cmd.split(" -o ps3recomp_host ")[1].split("&&")[0])
    sp.run(["clang++",obj,"CMakeFiles/ps3recomp_host.dir/runtime/host/host_stubs.c.o",
            *libs,"-o",exe],cwd=host,check=True)
    import os
    sp.run([exe, fixtures/"5368-0.ls", fixtures/"5668-0.ls"],check=True,timeout=30)
    sp.run([exe, fixtures/"5368-0.ls", fixtures/"5668-0.ls"],check=True,timeout=30,
           env=dict(os.environ, PS3_K3_UPSAMPLE_TILE="1",PS3_K3_UPSAMPLE_VK="0"))
