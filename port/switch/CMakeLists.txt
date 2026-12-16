cmake_minimum_required(VERSION 3.25)
project(scarfacenx LANGUAGES C CXX ASM)

# scarface-nx: Scarface: The World Is Yours (Xbox, recompiled x86 -> AArch64) for the Nintendo Switch.
# The game itself is not part of this tree: the NRO loads default.xbe and its folders from
# sdmc:/switch/scarfacenx/game, exactly as the PC and Android ports load the extracted disc.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(XBE_SDK_DIR "${REPO_ROOT}/sdk")
set(GEN_DIR "${REPO_ROOT}/generated/game")

if(NOT EXISTS "${GEN_DIR}/x86_func_mapping.cpp")
    message(FATAL_ERROR "Generated code missing in ${GEN_DIR}. Run xbe_recomp first.")
endif()

file(STRINGS "${REPO_ROOT}/config/game.toml" GAME_PARTITIONS REGEX "^partitions *=")
string(REGEX MATCH "[0-9]+" GAME_PARTITIONS "${GAME_PARTITIONS}")
if(NOT GAME_PARTITIONS)
    set(GAME_PARTITIONS 64)
endif()

set(GEN_SOURCES "${GEN_DIR}/x86_func_mapping.cpp")
math(EXPR LAST_PART "${GAME_PARTITIONS} - 1")
foreach(i RANGE ${LAST_PART})
    list(APPEND GEN_SOURCES "${GEN_DIR}/x86_recomp.${i}.cpp")
endforeach()

# The recompiled game code: one object library, so the -w and X86_GAME_CODE settings stay off the runtime.
add_library(Scarface_code OBJECT ${GEN_SOURCES})
target_include_directories(Scarface_code PRIVATE "${XBE_SDK_DIR}/runtime" "${GEN_DIR}")
target_compile_definitions(Scarface_code PRIVATE X86_GAME_CODE)
target_compile_options(Scarface_code PRIVATE
    -O2
    -w
    -fno-math-errno
    -fno-strict-aliasing
    -fexceptions
    -frtti
)

set(FIBER_ASM "${XBE_SDK_DIR}/runtime/cpu/fiber_switch_arm64.S")

set(RUNTIME_SOURCES
    "${XBE_SDK_DIR}/runtime/core/log.cpp"
    "${XBE_SDK_DIR}/runtime/cpu/dispatch.cpp"
    "${XBE_SDK_DIR}/runtime/cpu/fibers.cpp"
    "${FIBER_ASM}"
    "${XBE_SDK_DIR}/runtime/kernel/boot.cpp"
    "${XBE_SDK_DIR}/runtime/kernel/crypto.cpp"
    "${XBE_SDK_DIR}/runtime/kernel/disc.cpp"
    "${XBE_SDK_DIR}/runtime/kernel/files.cpp"
    "${XBE_SDK_DIR}/runtime/kernel/memory.cpp"
    "${XBE_SDK_DIR}/runtime/kernel/objects.cpp"
    "${XBE_SDK_DIR}/runtime/kernel/ordinals.cpp"
    "${XBE_SDK_DIR}/runtime/kernel/rtl.cpp"
    "${XBE_SDK_DIR}/runtime/kernel/threads.cpp"
    "${XBE_SDK_DIR}/runtime/kernel/xboxkrnl.cpp"
    "${XBE_SDK_DIR}/runtime/gpu/history.cpp"
    "${XBE_SDK_DIR}/runtime/gpu/render_thread.cpp"
    "${XBE_SDK_DIR}/runtime/gpu/shaders.cpp"
    "${XBE_SDK_DIR}/runtime/gpu/texture.cpp"
    "${XBE_SDK_DIR}/runtime/gpu/vertex.cpp"
    "${XBE_SDK_DIR}/runtime/xdk/bink.cpp"
    "${XBE_SDK_DIR}/runtime/xdk/crt_math.cpp"
    "${XBE_SDK_DIR}/runtime/xdk/d3d8.cpp"
    "${XBE_SDK_DIR}/runtime/xdk/dsound.cpp"
    "${XBE_SDK_DIR}/runtime/xdk/dsp_image.cpp"
    "${XBE_SDK_DIR}/runtime/xdk/xapi.cpp"
    "${REPO_ROOT}/src/game/hooks.cpp"
)

set(PORT_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/switch_platform.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/switch_memory.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/switch_app.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/switch_game_info.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/switch_input.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/switch_audio.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/switch_community.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/switch_adpf.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/switch_main.cpp"
    "${REPO_ROOT}/port/android/xnet_stub.cpp"
    "${REPO_ROOT}/port/android/kbm_stub.cpp"
)

# The backend factory (gpu::CreateBackend) comes from exactly one of the two: the Vulkan backend when the NVK SDK is
# enabled, otherwise the headless one that only tracks state.
if(NOT SCARFACE_SWITCH_VULKAN)
    list(APPEND PORT_SOURCES "${REPO_ROOT}/port/android/headless_backend.cpp")
endif()

# The same settings.toml is embedded in the NRO and written to the SD card on the first run.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/settings.toml")
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/settings.toml" SCARFACE_SETTINGS_DEFAULT)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/settings_default.h.in" "${CMAKE_CURRENT_BINARY_DIR}/settings_default.h" @ONLY)

set(ALL_SOURCES ${RUNTIME_SOURCES} ${PORT_SOURCES})
if(SCARFACE_SWITCH_VULKAN)
    list(APPEND ALL_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/switch_vk_context.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/switch_glslang.cpp"
        "${REPO_ROOT}/port/android/vk_shaders.cpp"
        "${REPO_ROOT}/port/android/vk_upscaler.cpp"
        "${REPO_ROOT}/port/android/vk_tex_neon.cpp"
        "${REPO_ROOT}/port/android/vk_backend.cpp"
    )
endif()

add_executable(scarfacenx $<TARGET_OBJECTS:Scarface_code> ${ALL_SOURCES})

# port/switch first for the platform headers; the shared Android ones (android_app.h, vk_context.h, ...) come next.
target_include_directories(scarfacenx PRIVATE
    "${REPO_ROOT}/src"
    "${XBE_SDK_DIR}/runtime"
    "${GEN_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_BINARY_DIR}"
    "${REPO_ROOT}/port/android"
)
target_compile_options(scarfacenx PRIVATE
    -O2
    -fno-strict-aliasing
    -fexceptions
    -frtti
)
target_compile_definitions(scarfacenx PRIVATE __SWITCH__)
# newlib lacks some POSIX calls the shared runtime makes; the declarations reach every C/C++ source this way.
target_compile_options(scarfacenx PRIVATE
    "$<$<COMPILE_LANGUAGE:C,CXX>:-include>"
    "$<$<COMPILE_LANGUAGE:C,CXX>:${CMAKE_CURRENT_SOURCE_DIR}/switch_compat.h>")

# switch_platform.cpp wraps libnx's thread creation to reap detached pthreads; the flags make the __wrap_ hooks take.
target_link_options(scarfacenx PRIVATE
    -Wl,--wrap=threadCreate
    -Wl,--wrap=threadClose
)

if(SCARFACE_SWITCH_VULKAN)
    target_compile_definitions(scarfacenx PRIVATE SCARFACE_SWITCH_VULKAN=1)
    if(NOT SCARFACE_NVK_SDK)
        set(SCARFACE_NVK_SDK "${REPO_ROOT}/third_party/nvk")
    endif()
    if(NOT EXISTS "${SCARFACE_NVK_SDK}/lib/libvulkan.a")
        message(FATAL_ERROR "NVK not found in ${SCARFACE_NVK_SDK}. Build mesa-switch and copy lib/libvulkan.a and include/ there, or set SCARFACE_NVK_SDK.")
    endif()
    set(GLSLANG_DIR "${REPO_ROOT}/third_party/glslang")
    target_include_directories(scarfacenx PRIVATE "${SCARFACE_NVK_SDK}/include" "${GLSLANG_DIR}/include")
    target_link_directories(scarfacenx PRIVATE "${SCARFACE_NVK_SDK}/lib")
    target_link_libraries(scarfacenx PRIVATE
        "${SCARFACE_NVK_SDK}/lib/libvulkan.a"
        "${GLSLANG_DIR}/lib/libglslang.a"
        "${GLSLANG_DIR}/lib/libglslang-default-resource-limits.a"
        # Mesa's xmlconfig (driconf loading on the SD card) needs expat, the shader cache compresses with zstd, and the
        # rest of Mesa uses zlib.
        expat
        zstd
        z
    )
endif()

nx_generate_nacp(scarfacenx_nacp
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/scarfacenx.nacp"
    NAME "Scarface: The World Is Yours"
    AUTHOR "scarface-nx"
    VERSION "0.1.0")
nx_create_nro(scarfacenx
    ICON "${CMAKE_CURRENT_SOURCE_DIR}/scarfacenx_icon.jpg"
    NACP "${CMAKE_CURRENT_BINARY_DIR}/scarfacenx.nacp"
    OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/scarfacenx.nro")
