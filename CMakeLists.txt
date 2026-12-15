cmake_minimum_required(VERSION 3.20)
project(ProjectVisari LANGUAGES C CXX DESCRIPTION "Project Visari — Linux research port")

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|amd64|AMD64)$")
    message(FATAL_ERROR "Project Visari currently targets Linux x86-64.")
endif()
if(NOT CMAKE_C_COMPILER_ID STREQUAL "Clang" OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    message(FATAL_ERROR "Configure a fresh build with CC=clang CXX=clang++ (required for SPU musttail).")
endif()
set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(PS3RECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.local/ps3recomp")
set(GENERATED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/generated")
set(RECOMP_DIR "${GENERATED_DIR}/ppu")
set(SPU_DIR "${GENERATED_DIR}/policy")
if(NOT EXISTS "${PS3RECOMP_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "Run python3 tools/prepare_sdk.py first.")
endif()
if(NOT EXISTS "${GENERATED_DIR}/spu/sources.cmake" OR NOT EXISTS "${RECOMP_DIR}/ppu_recomp.h")
    message(FATAL_ERROR "Run python3 tools/generate.py /path/to/EBOOT.elf first.")
endif()

find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
find_package(SDL2 REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(CAIRO REQUIRED cairo)
# Static glslang packages can reference Threads::Threads on Ubuntu.
find_package(Threads REQUIRED)
find_package(glslang CONFIG REQUIRED)
find_program(K3_GLSLANG glslangValidator REQUIRED)
set(PS3RECOMP_RSX_VULKAN ON CACHE BOOL "Use the Vulkan backend")
set(PS3RECOMP_BUILD_TESTS OFF CACHE BOOL "Build upstream SDK tests")
add_subdirectory("${PS3RECOMP_DIR}" ps3recomp_sdk EXCLUDE_FROM_ALL)
include(cmake/Runtime.cmake)
target_sources(ps3recomp_runtime PRIVATE src/renderer/command_stream.c)
set_property(SOURCE "${PS3RECOMP_DIR}/libs/video/cellGcmSys.c"
                    "${PS3RECOMP_DIR}/libs/video/rsx_draw_engine.c" src/renderer/command_stream.c
             TARGET_DIRECTORY ps3recomp_runtime APPEND PROPERTY INCLUDE_DIRECTORIES
             "${CMAKE_CURRENT_SOURCE_DIR}/src/renderer" "${PS3RECOMP_DIR}/libs/video")
set_property(SOURCE "${PS3RECOMP_DIR}/libs/video/cellGcmSys.c"
                    "${PS3RECOMP_DIR}/libs/video/rsx_draw_engine.c"
             TARGET_DIRECTORY ps3recomp_runtime APPEND PROPERTY COMPILE_DEFINITIONS K3_RENDER_STREAM)
set_property(SOURCE src/renderer/command_stream.c TARGET_DIRECTORY ps3recomp_runtime
             APPEND PROPERTY COMPILE_OPTIONS -O2)
add_executable(visari-replay src/renderer/replay.c)
target_include_directories(visari-replay PRIVATE "${PS3RECOMP_DIR}/include" "${PS3RECOMP_DIR}/libs/video")
target_compile_options(visari-replay PRIVATE -O2)
target_link_libraries(visari-replay PRIVATE ps3recomp_runtime)
add_executable(visari-indices src/renderer/indices.cpp)
target_include_directories(visari-indices PRIVATE "${PS3RECOMP_DIR}/include" "${PS3RECOMP_DIR}/libs/video")
target_compile_options(visari-indices PRIVATE -O2)
target_link_libraries(visari-indices PRIVATE ps3recomp_runtime)

file(GLOB RECOMP_SOURCES CONFIGURE_DEPENDS "${RECOMP_DIR}/ppu_recomp_*.cpp")
file(GLOB SPU_LIFTED CONFIGURE_DEPENDS "${SPU_DIR}/*/spu_recomp.c")
include("${GENERATED_DIR}/spu/sources.cmake")
list(LENGTH RECOMP_SOURCES ppu_count)
list(LENGTH SPU_LIFTED policy_count)
list(LENGTH SPU_GENERATED_SOURCES embedded_count)
if(NOT ppu_count EQUAL 75 OR NOT policy_count EQUAL 50 OR NOT embedded_count EQUAL 18)
    message(FATAL_ERROR "Incomplete BCUS98234 1.00 translation. Check generated/ and the generation log.")
endif()
set(SPU_SOURCES ${SPU_LIFTED}
    "${PS3RECOMP_DIR}/runtime/spu/spu_dispatch_mt.c"
    "${SPU_DIR}/spu_workloads.c"
    src/policy/game_spu_register.c
    src/policy/jobmods_register.c
    ${SPU_GENERATED_SOURCES})
include(cmake/Policy.cmake)

add_executable(Killzone3Recomp
    src/main.cpp src/shader_prewarm.cpp src/text_prewarm.cpp src/display.cpp
    src/spurs_queue.cpp src/ppu_fibers.cpp
    ${PS3RECOMP_SCAFFOLD} ${HLE_NID_TABLE} ${RECOMP_SOURCES} ${SPU_SOURCES})
set_source_files_properties(src/spurs_queue.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${PS3RECOMP_DIR}/libs/spurs")
target_include_directories(Killzone3Recomp PRIVATE
    "${RECOMP_DIR}" "${SPU_DIR}" "${PS3RECOMP_DIR}/include"
    "${PS3RECOMP_DIR}/runtime/ppu" "${PS3RECOMP_DIR}/runtime/spu"
    "${PS3RECOMP_DIR}/runtime/memory" "${PS3RECOMP_DIR}/runtime/syscalls"
    "${PS3RECOMP_DIR}/runtime/platform" "${PS3RECOMP_DIR}/libs/video")
set_source_files_properties(src/display.cpp PROPERTIES INCLUDE_DIRECTORIES "${CAIRO_INCLUDE_DIRS};${SDL2_INCLUDE_DIRS}")
target_link_libraries(Killzone3Recomp PRIVATE ps3recomp_runtime ${CAIRO_LINK_LIBRARIES})
# The PPU lift relies on wrapping signed arithmetic. Never contract FP operations implicitly.
target_compile_options(Killzone3Recomp PRIVATE
    -Wall -Wextra -Wno-unused-parameter -fno-strict-aliasing -fwrapv)
set_source_files_properties(${RECOMP_SOURCES} PROPERTIES COMPILE_OPTIONS "-w;-ffp-contract=off")
if(K3_OPT_PPU_VMX)
    set(K3_VMX_UNITS ${RECOMP_SOURCES})
    list(FILTER K3_VMX_UNITS INCLUDE REGEX "/ppu_recomp_(013|056|057)\\.cpp$")
    set_property(SOURCE ${K3_VMX_UNITS} APPEND PROPERTY COMPILE_OPTIONS "$<$<CONFIG:>:-O1>")
endif()

enable_testing()
add_test(NAME index_stream COMMAND visari-indices --self-test)
set(VIDEO_DIR "${PS3RECOMP_DIR}/libs/video")
add_executable(test_hybrid_gcm "${VIDEO_DIR}/tests/test_gcm_flip_stream.c"
    "${VIDEO_DIR}/rsx_dispatch.c" src/renderer/command_stream.c)
add_executable(test_hybrid_draw tests/test_hybrid_draw.c
    "${VIDEO_DIR}/rsx_draw_engine.c" "${VIDEO_DIR}/rsx_dispatch.c"
    "${VIDEO_DIR}/rsx_vertex_compact.c" "${VIDEO_DIR}/rsx_texture_layout.c"
    "${VIDEO_DIR}/rsx_vp_decompiler.c" "${VIDEO_DIR}/rsx_fp_decompiler.c"
    src/renderer/command_stream.c)
foreach(test IN ITEMS test_hybrid_gcm test_hybrid_draw)
    target_include_directories(${test} PRIVATE "${PS3RECOMP_DIR}/include" "${VIDEO_DIR}" src/renderer)
    target_compile_definitions(${test} PRIVATE K3_RENDER_STREAM TEST_TRANSFORM_STREAM)
    target_compile_options(${test} PRIVATE -O2 -UNDEBUG -ffunction-sections -fdata-sections)
    target_link_options(${test} PRIVATE -Wl,--gc-sections)
    target_link_libraries(${test} PRIVATE pthread m)
    add_test(NAME ${test} COMMAND ${test})
    set_tests_properties(${test} PROPERTIES ENVIRONMENT "PS3_K3_RENDERER=hybrid;PS3_RSX_DENSE16=1")
endforeach()
add_executable(test_readback tests/test_readback.c)
target_include_directories(test_readback PRIVATE "${PS3RECOMP_DIR}/include"
    "${PS3RECOMP_DIR}/libs/video" "${PS3RECOMP_DIR}/runtime/spu")
target_compile_options(test_readback PRIVATE -O2 -ffp-contract=off -ffunction-sections -fdata-sections -UNDEBUG)
target_link_options(test_readback PRIVATE -Wl,--gc-sections)
add_test(NAME readback COMMAND test_readback)
set_tests_properties(readback PROPERTIES SKIP_RETURN_CODE 77)
add_executable(test_fp16_rows tests/test_fp16_rows.c "${PS3RECOMP_DIR}/libs/video/rsx_texture_layout.c")
target_include_directories(test_fp16_rows PRIVATE "${PS3RECOMP_DIR}/include" "${PS3RECOMP_DIR}/libs/video")
target_compile_options(test_fp16_rows PRIVATE -O2 -mssse3 -UNDEBUG)
add_test(NAME fp16_rows COMMAND test_fp16_rows)
set_tests_properties(fp16_rows PROPERTIES ENVIRONMENT "PS3_RSX_VECTOR_FP16=1")
add_test(NAME text_pages COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_text_pages.py")
if(K3_ZEN3_POST AND K3_ZEN3_GEOMETRY)
    add_test(NAME post_loops COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_blurs.py")
endif()
