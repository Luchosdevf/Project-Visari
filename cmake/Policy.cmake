#   SPU_USE_DISPATCH_MT -- route SPU_IB_DISPATCH through the musttail path.
#   -O2                 -- optimize SPU sources even when CMAKE_BUILD_TYPE
#                          is empty and the generated PPU has no default -O.
set_source_files_properties(${SPU_SOURCES} PROPERTIES
    INCLUDE_DIRECTORIES "${PS3RECOMP_DIR}/runtime/spu"
    COMPILE_DEFINITIONS SPU_USE_DISPATCH_MT)
set_source_files_properties(${SPU_SOURCES} PROPERTIES COMPILE_OPTIONS "-O2")
# Match the SDK's vector helpers in the lifted code. Keep this after
# the optimization setting above, which replaces COMPILE_OPTIONS.
set_property(SOURCE ${SPU_SOURCES} APPEND PROPERTY COMPILE_OPTIONS -msse4.1)

# Campaign post-processing and audio use many packed SPU float
# operations. Select AVX2 at runtime without raising the CPU floor.
set(K3_CAMPAIGN_SPU_JOBS ${SPU_SOURCES})
list(FILTER K3_CAMPAIGN_SPU_JOBS INCLUDE REGEX "/k3_(post|wws)_[^/]+/spu_recomp\\.c$")
set_property(SOURCE ${K3_CAMPAIGN_SPU_JOBS} APPEND PROPERTY
             COMPILE_DEFINITIONS SPU_AVX2_DISPATCH)
set_property(SOURCE ${K3_CAMPAIGN_SPU_JOBS} APPEND PROPERTY
             COMPILE_OPTIONS -ffp-contract=off)
# Enable native kernels on the tested machine for fresh builds.
# Do not infer the target CPU when cross-compiling.
set(K3_NATIVE_5600G OFF)
if(NOT CMAKE_CROSSCOMPILING AND EXISTS "/proc/cpuinfo")
    file(STRINGS "/proc/cpuinfo" K3_HOST_MODEL LIMIT_COUNT 1 REGEX "^model name")
    if(K3_HOST_MODEL MATCHES "AMD Ryzen 5 5600G ")
        set(K3_NATIVE_5600G ON)
    endif()
endif()
option(K3_ZEN3_POST "Target Zen 3 for the lifted SPU post-processing jobs" ${K3_NATIVE_5600G})
option(K3_POST_COMPUTE "Build experimental Vulkan post kernels (requires Zen 3 post)" OFF)
if(K3_POST_COMPUTE AND NOT (K3_ZEN3_POST AND PS3RECOMP_RSX_VULKAN))
    message(FATAL_ERROR "K3_POST_COMPUTE needs K3_ZEN3_POST and Vulkan")
endif()
option(K3_ZEN3_POST_81E80 "Build the two experimental jm_post 01181E80 row kernels" OFF)
if(K3_ZEN3_POST)
    set(K3_POST_JOBS ${K3_CAMPAIGN_SPU_JOBS})
    list(FILTER K3_POST_JOBS INCLUDE REGEX "/k3_(post_|wws_01184580/)")
    if(K3_ZEN3_POST_81E80)
        list(APPEND K3_POST_JOBS "${SPU_DIR}/k3_wws_01181e80/spu_recomp.c")
    endif()
    set_property(SOURCE ${K3_POST_JOBS} APPEND PROPERTY
                 COMPILE_OPTIONS -march=znver3)
endif()
option(K3_ZEN3_GEOMETRY "Zen 3 SIMD for LightProbes and Skinning" ${K3_NATIVE_5600G})
if(K3_ZEN3_GEOMETRY)
    option(K3_GFX_CC280 "Use SIMD byte moves and FI in WWS 011CC280" ${K3_NATIVE_5600G})
    if(K3_GFX_CC280)
        set_property(SOURCE "${SPU_DIR}/k3_wws_011cc280/spu_recomp.c" APPEND PROPERTY
                     COMPILE_DEFINITIONS K3_GFX_CC280)
    endif()
    option(K3_GFX_BYTES "Use SIMD byte moves in WWS 01104A00" ${K3_NATIVE_5600G})
    if(K3_GFX_BYTES)
        set_property(SOURCE "${SPU_DIR}/k3_wws_01104a00/spu_recomp.c" APPEND PROPERTY
                     COMPILE_DEFINITIONS K3_GFX_BYTES)
    endif()
    option(K3_ZEN3_PB "Tune PB.Geometry for Zen 3" ${K3_NATIVE_5600G})
    if(K3_ZEN3_PB)
        set_property(SOURCE "${SPU_DIR}/k3_wws_0111cc80/spu_recomp.c" APPEND PROPERTY
                     COMPILE_OPTIONS -march=znver3)
        option(K3_PB_SELECTORS "Use precomputed PB.Geometry byte selectors" ${K3_NATIVE_5600G})
        if(K3_PB_SELECTORS)
            # The two extra overlays are normally interpreted. When enabled
            # by the experimental launcher, use the same descriptor selectors
            # as PB.Geometry without changing the generated translation.
            set_property(SOURCE "${SPU_DIR}/k3_wws_0111cc80/spu_recomp.c"
                         "${SPU_DIR}/k3_wws_01140f00/spu_recomp.c"
                         "${SPU_DIR}/k3_wws_010e4380/spu_recomp.c" APPEND PROPERTY
                         COMPILE_OPTIONS -include "${CMAKE_CURRENT_SOURCE_DIR}/src/policy/pb_selectors.h")
        endif()
    endif()
    set(K3_GEOMETRY_JOBS ${K3_CAMPAIGN_SPU_JOBS})
    list(FILTER K3_GEOMETRY_JOBS INCLUDE REGEX "/k3_wws_(01031280|01039000|01041100|0104e880|01059680|010e4380|010f2180|01100f00|01104a00|01140f00|01191700|011cc280|skinning)/")
    set_property(SOURCE ${K3_GEOMETRY_JOBS} APPEND PROPERTY
                 COMPILE_OPTIONS -march=znver3)
    set_property(SOURCE ${K3_GEOMETRY_JOBS} APPEND PROPERTY
                 COMPILE_DEFINITIONS K3_GEOMETRY_SIMD)
endif()
if(K3_ZEN3_POST OR K3_ZEN3_GEOMETRY)
    set(UP_DIR "${SPU_DIR}/k3_post_upsample")
    set(K3_KERNEL_JOBS "")
    if(K3_ZEN3_GEOMETRY)
        list(APPEND K3_KERNEL_JOBS k3_wws_skinning k3_wws_01100f00)
    endif()
    if(K3_ZEN3_POST)
        list(APPEND K3_KERNEL_JOBS k3_post_mlaa k3_post_transpose k3_post_depth_of_field k3_post_motion_blur k3_post_vignette
             k3_post_horizontal_blur k3_post_vertical_blur k3_wws_01184580)
        if(K3_ZEN3_POST_81E80)
            list(APPEND K3_KERNEL_JOBS k3_wws_01181e80)
        endif()
    endif()
    foreach(job IN LISTS K3_KERNEL_JOBS)
        set(job_c "${SPU_DIR}/${job}/spu_recomp.c")
        set(kernel "${CMAKE_CURRENT_BINARY_DIR}/${job}.inc")
        add_custom_command(OUTPUT "${kernel}"
            COMMAND "${Python3_EXECUTABLE}" "${UP_DIR}/kernel.py" "${job_c}" "${kernel}"
            DEPENDS "${job_c}" "${UP_DIR}/kernel.py" VERBATIM)
        set_property(SOURCE "${job_c}" APPEND PROPERTY OBJECT_DEPENDS "${kernel}")
        set_property(SOURCE "${job_c}" APPEND PROPERTY
                     COMPILE_DEFINITIONS K3_POST_KERNEL="${kernel}")
    endforeach()
endif()
if(K3_ZEN3_POST)
    set(UP_KERNEL "${CMAKE_CURRENT_BINARY_DIR}/k3_upsample.inc")
    add_custom_command(OUTPUT "${UP_KERNEL}"
        COMMAND "${Python3_EXECUTABLE}" "${UP_DIR}/kernel.py"
                "${UP_DIR}/spu_recomp.c" "${UP_KERNEL}"
        DEPENDS "${UP_DIR}/spu_recomp.c" "${UP_DIR}/kernel.py" VERBATIM)
    set_property(SOURCE "${UP_DIR}/spu_recomp.c" APPEND PROPERTY
                 OBJECT_DEPENDS "${UP_KERNEL}")
    set_property(SOURCE "${UP_DIR}/spu_recomp.c" APPEND PROPERTY
                 INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}")
    set_property(SOURCE "${UP_DIR}/spu_recomp.c" APPEND PROPERTY
                 COMPILE_DEFINITIONS K3_UPSAMPLE_SIMD)
    if(PS3RECOMP_RSX_VULKAN)
        if(K3_POST_COMPUTE)
            foreach(effect IN ITEMS mlaa motion_blur depth_of_field horizontal_blur vertical_blur upsample)
                set(job_c "${SPU_DIR}/k3_post_${effect}/spu_recomp.c")
                set(header "${CMAKE_CURRENT_BINARY_DIR}/k3_${effect}_compute.h")
                add_custom_command(OUTPUT "${header}"
                    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/post_compute.py"
                            "${effect}" "${PS3RECOMP_DIR}" "${K3_GLSLANG}" "${header}"
                    DEPENDS "${job_c}" "${UP_DIR}/kernel.py" "${PROJECT_SOURCE_DIR}/tools/post_compute.py"
                            "${PROJECT_SOURCE_DIR}/tools/post_math.glsl"
                            "${PS3RECOMP_DIR}/runtime/spu/spu_helpers.h" VERBATIM)
                set_property(SOURCE "${job_c}" APPEND PROPERTY OBJECT_DEPENDS "${header}")
                set_property(SOURCE "${job_c}" APPEND PROPERTY COMPILE_DEFINITIONS
                    K3_POST_SPV="${header}" K3_POST_EFFECT="${effect}")
            endforeach()
        endif()
        set(post_modes tile scene scene_direct)
        if(K3_POST_COMPUTE)
            list(APPEND post_modes chain)
            set_property(SOURCE "${UP_DIR}/spu_recomp.c" APPEND PROPERTY
                         COMPILE_DEFINITIONS K3_CHAIN_COMPUTE)
        endif()
        foreach(mode IN LISTS post_modes)
            set(header "${CMAKE_CURRENT_BINARY_DIR}/k3_${mode}_spv.h")
            set(defines "")
            if(mode STREQUAL "scene")
                set(defines -DRESIDENT_SCENE)
            elseif(mode STREQUAL "scene_direct")
                set(defines -DRESIDENT_SCENE -DDIRECT_IMAGE)
            elseif(mode STREQUAL "chain")
                set(defines -DFUSED_CHAIN)
            endif()
            add_custom_command(OUTPUT "${header}"
                COMMAND "${K3_GLSLANG}" -V ${defines} "${UP_DIR}/tile.comp"
                        --vn k3_${mode}_spv -o "${header}"
                DEPENDS "${UP_DIR}/tile.comp" VERBATIM)
            set_property(SOURCE "${UP_DIR}/spu_recomp.c" APPEND PROPERTY OBJECT_DEPENDS "${header}")
        endforeach()
        set_property(SOURCE "${UP_DIR}/spu_recomp.c" APPEND PROPERTY
                     COMPILE_DEFINITIONS K3_TILE_COMPUTE K3_SCENE_COMPUTE)
    endif()
endif()
