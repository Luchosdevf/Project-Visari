# The SPURS render policy interprets streamed code during gameplay. Optimize
# the interpreter separately from the channel callbacks in the default build.
set_property(SOURCE "${PS3RECOMP_DIR}/runtime/spu/spu_interp.c"
             TARGET_DIRECTORY ps3recomp_runtime APPEND PROPERTY COMPILE_OPTIONS
             "$<$<CONFIG:>:-O3>")
option(K3_SPU_DECODE_ON_USE "Decode SPU immediate operands inside opcode handlers" ON)
option(K3_SPU_TRACE_GATE "Group inactive interpreter diagnostics outside dispatch" ON)
if(K3_SPU_TRACE_GATE)
    set_property(SOURCE "${PS3RECOMP_DIR}/runtime/spu/spu_interp.c"
                 TARGET_DIRECTORY ps3recomp_runtime APPEND PROPERTY COMPILE_DEFINITIONS
                 SPU_INTERP_TRACE_GATE)
endif()
if(K3_SPU_DECODE_ON_USE)
    set_property(SOURCE "${PS3RECOMP_DIR}/runtime/spu/spu_interp.c"
                 TARGET_DIRECTORY ps3recomp_runtime APPEND PROPERTY COMPILE_DEFINITIONS
                 SPU_DECODE_ON_USE)
endif()
# WWS streams unlifted jobs above the manager's entry points. Preserve
# lookups for the entire span of every resident overlay, even after DMA.
option(K3_SPU_REJOIN_LIMIT "Skip impossible interpreter handoffs above registered code" ON)
if(K3_SPU_REJOIN_LIMIT)
    set_property(SOURCE "${PS3RECOMP_DIR}/runtime/spu/spu_interp.c"
                        "${PS3RECOMP_DIR}/runtime/spu/spu_channels.c"
                 TARGET_DIRECTORY ps3recomp_runtime APPEND PROPERTY COMPILE_DEFINITIONS
                 SPU_INTERP_REJOIN_LIMIT)
endif()
set_property(SOURCE "${PS3RECOMP_DIR}/runtime/spu/spu_channels.c"
             TARGET_DIRECTORY ps3recomp_runtime APPEND PROPERTY COMPILE_OPTIONS
             "$<$<CONFIG:>:-O2>")
# The SPU drain checks every lifted trampoline hop (also when lockstep
# and tracing are disabled). Keep these flags local to this port.
option(K3_OPT_SPU_DRAIN "Optimize native SPU trampoline and lockstep checks" ON)
if(K3_OPT_SPU_DRAIN)
    set_property(SOURCE "${PS3RECOMP_DIR}/runtime/spu/spu_drain.c"
                        "${PS3RECOMP_DIR}/runtime/spu/spu_lockstep.c"
                 TARGET_DIRECTORY ps3recomp_runtime APPEND PROPERTY COMPILE_OPTIONS
                 "$<$<CONFIG:>:-O2>")
endif()
option(K3_OPT_PPU_VMX "Optimize hot VMX-heavy PPU translation units" OFF)
# ppu_loader also contains the out-of-line VM stores, reservation
# handling, and dispatch. This does not recompile the generated PPU.
option(K3_OPT_PPU_VM "Optimize PPU memory access and dispatch helpers" OFF)
if(K3_OPT_PPU_VM)
    set_property(SOURCE "${PS3RECOMP_DIR}/runtime/ppu/ppu_loader.cpp"
                 APPEND PROPERTY COMPILE_OPTIONS "$<$<CONFIG:>:-O2>" -ffp-contract=off)
endif()
# The scheduler and reservation notifications run on every policy switch.
set_property(SOURCE "${PS3RECOMP_DIR}/libs/spurs/cellSpurs.c"
                    "${PS3RECOMP_DIR}/runtime/spu/spurs_policy.c"
                    "${PS3RECOMP_DIR}/runtime/spu/spu_coherency.c"
             TARGET_DIRECTORY ps3recomp_runtime APPEND PROPERTY COMPILE_OPTIONS
             "$<$<CONFIG:>:-O2>")
pkg_check_modules(XXHASH QUIET IMPORTED_TARGET libxxhash>=0.8.0)
if(XXHASH_FOUND)
    target_link_libraries(ps3recomp_runtime PRIVATE PkgConfig::XXHASH)
    set_property(SOURCE "${PS3RECOMP_DIR}/libs/video/rsx_draw_engine.c"
                 TARGET_DIRECTORY ps3recomp_runtime APPEND PROPERTY COMPILE_DEFINITIONS
                 PS3_RSX_HAVE_XXH3)
endif()
# The default Ninja build has no build type. Optimize the measured RSX
# draw, texture and vertex paths without recompiling all lifted PPU code.
set_property(SOURCE "${PS3RECOMP_DIR}/libs/video/rsx_draw_engine.c"
                    "${PS3RECOMP_DIR}/libs/video/cellGcmSys.c"
                    "${PS3RECOMP_DIR}/libs/video/rsx_dispatch.c"
                    "${PS3RECOMP_DIR}/libs/video/rsx_commands.c"
                    "${PS3RECOMP_DIR}/libs/video/rsx_texture_layout.c"
                    "${PS3RECOMP_DIR}/libs/video/rsx_vertex_compact.c"
                    "${PS3RECOMP_DIR}/libs/video/rsx_vulkan_backend.c"
             TARGET_DIRECTORY ps3recomp_runtime APPEND PROPERTY COMPILE_OPTIONS
             "$<$<CONFIG:>:-O2>")

# Program sizing and input analysis also run on draws with cached pipelines.
option(K3_OPT_RSX_PROGRAMS "Optimize RSX shader analysis in untyped builds" ON)
if(K3_OPT_RSX_PROGRAMS)
    set_property(SOURCE "${PS3RECOMP_DIR}/libs/video/rsx_fp_decompiler.c"
                        "${PS3RECOMP_DIR}/libs/video/rsx_vp_decompiler.c"
                 TARGET_DIRECTORY ps3recomp_runtime APPEND PROPERTY COMPILE_OPTIONS
                 "$<$<CONFIG:>:-O2>")
endif()

# ---------------------------------------------------------------------------
# The HLE NID table
# ---------------------------------------------------------------------------
set(HLE_NID_TABLE "${CMAKE_CURRENT_BINARY_DIR}/ppu_hle_nids.cpp")
# The generator discovers handlers from library definitions. Rebuild when
# an existing module changes, and reconfigure when a new module is added.
file(GLOB_RECURSE HLE_NID_SOURCES CONFIGURE_DEPENDS
    "${PS3RECOMP_DIR}/libs/*.c")
# A removed input cannot make the output older than a remaining dependency.
# Track the list itself so deletions also remove stale handler references.
set(HLE_NID_SOURCE_LIST "${CMAKE_CURRENT_BINARY_DIR}/hle_nid_sources.txt")
file(GENERATE OUTPUT "${HLE_NID_SOURCE_LIST}" CONTENT "${HLE_NID_SOURCES}\n")
add_custom_command(
    OUTPUT "${HLE_NID_TABLE}"
    COMMAND "${Python3_EXECUTABLE}"
            "${PS3RECOMP_DIR}/tools/gen_hle_nids.py"
            --out "${HLE_NID_TABLE}" --all
    DEPENDS "${PS3RECOMP_DIR}/tools/gen_hle_nids.py"
            "${PS3RECOMP_DIR}/tools/nid_database.py"
            ${HLE_NID_SOURCES} "${HLE_NID_SOURCE_LIST}"
    COMMENT "Generating the HLE NID -> handler table" VERBATIM)
message(STATUS "HLE NID table:   generated (every module)")

# The PPU boot scaffold is compiled here rather than taken from the runtime
# library: every one of these files #includes the lifter's per-game
# ppu_recomp.h, so they can only be built against a particular lift.
set(PS3RECOMP_SCAFFOLD
    "${PS3RECOMP_DIR}/runtime/ppu/ppu_loader.cpp"
    "${PS3RECOMP_DIR}/runtime/ppu/ppu_hle.cpp"
    "${PS3RECOMP_DIR}/runtime/ppu/ppu_fs.cpp"
    "${PS3RECOMP_DIR}/runtime/ppu/ppu_sysprx.cpp"
)
