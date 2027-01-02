cmake_minimum_required(VERSION 3.20)
project(pnt_ohos_native LANGUAGES CXX ASM)
option(WITH_GUEST_TESTS "Enable the HarmonyOS guest test entry" OFF)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# The PocketNT tree: kernel/, driver/ and setup/ are the project's own sources.
get_filename_component(POCKETNT_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
add_compile_options("-ffile-prefix-map=${POCKETNT_SOURCE}=.")

# A native child process can only run code from a shared library, so the kernel
# is compiled into libpnt_ohos_child.so together with its entry point.
file(GLOB kernel_sources CONFIGURE_DEPENDS
    "${POCKETNT_SOURCE}/kernel/src/*.cpp"
    "${POCKETNT_SOURCE}/kernel/src/*.S"
    "${POCKETNT_SOURCE}/kernel/src/nt/*.cpp"
    "${POCKETNT_SOURCE}/kernel/src/win32k/*.cpp")
# The HarmonyOS trap implementation handles both signal dispatch and ARM64 state.
list(FILTER kernel_sources EXCLUDE REGEX "/(hostmap|trap(_arm64)?|unaligned)[.]cpp$")
add_library(nt_kernel OBJECT ${kernel_sources} host/session/trap.cpp host/session/unaligned.cpp host/filesystem/hard_links.cpp)
target_include_directories(nt_kernel PRIVATE "${POCKETNT_SOURCE}/kernel/src" host/filesystem host/graphics)
target_compile_options(nt_kernel PRIVATE
    -ffixed-x18 -fno-sanitize=shadow-call-stack -fno-rtti
    -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
set_target_properties(nt_kernel PROPERTIES
    POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden)

file(GLOB setup_sources CONFIGURE_DEPENDS "${POCKETNT_SOURCE}/setup/*.cpp")
add_library(nt_setup OBJECT ${setup_sources})
set_target_properties(nt_setup PROPERTIES
    POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden)

# Standalone command line entries, used by the build machine tests.
add_executable(pocketnt host/cli/kernel_cli.cpp $<TARGET_OBJECTS:nt_kernel>)
target_link_options(pocketnt PRIVATE -static -Wl,-z,noexecstack -Wl,--image-base=0x20000000)
add_executable(pntsetup host/cli/setup_cli.cpp $<TARGET_OBJECTS:nt_setup>)
target_link_options(pntsetup PRIVATE -static)

# The session and installer native child processes (ohos/app/entry/src/main/module.json5).
add_library(pnt_ohos_child SHARED
    host/session/child_entry.cpp
    host/session/windows_root.cpp
    host/graphics/graphics_probe.cpp
    $<TARGET_OBJECTS:nt_kernel>
    $<TARGET_OBJECTS:nt_setup>)
target_include_directories(pnt_ohos_child PRIVATE
    "${POCKETNT_SOURCE}/driver/common" "${POCKETNT_SOURCE}/kernel/src")
target_link_options(pnt_ohos_child PRIVATE -Wl,--exclude-libs,ALL)
target_link_libraries(pnt_ohos_child PRIVATE ipc_capi)

# The application's own library: display, audio, input and the renderer launcher.
add_library(pnt_ohos SHARED
    host/audio/playback.cpp
    host/app/application.cpp
    host/app/display.cpp
    host/app/desktop_gl.cpp
    host/session/windows_root.cpp
    host/process/phone_process.cpp
    host/graphics/graphics_launcher.cpp)
target_include_directories(pnt_ohos PRIVATE
    host/audio host/session host/process host/graphics "${POCKETNT_SOURCE}/driver/common")
target_link_libraries(pnt_ohos PRIVATE child_process ipc_capi libace_napi.z.so native_window native_buffer EGL GLESv3 qos uv ohaudio hilog_ndk.z net_connection)
if(WITH_GUEST_TESTS)
    target_compile_definitions(pnt_ohos PRIVATE WITH_GUEST_TESTS)
    target_compile_definitions(pnt_ohos_child PRIVATE WITH_GUEST_TESTS)
    # A guest test's kernel ends with _exit; its original status goes into the test result.
    target_link_options(pnt_ohos_child PRIVATE -Wl,--wrap=_exit)
endif()

# The host halves of the Windows drivers, each in its own native child process.
add_library(pnt_ohos_renderer SHARED
    host/graphics/renderer_probe.cpp
    ${POCKETNT_SOURCE}/driver/gpu/astc.cpp
    ${POCKETNT_SOURCE}/driver/gpu/bptc.cpp
    ${POCKETNT_SOURCE}/driver/gpu/dxbc.cpp
    ${POCKETNT_SOURCE}/driver/gpu/server.cpp)
target_include_directories(pnt_ohos_renderer PRIVATE host/graphics "${POCKETNT_SOURCE}/driver/gpu")
set_source_files_properties(${POCKETNT_SOURCE}/driver/gpu/server.cpp PROPERTIES COMPILE_DEFINITIONS main=pocketnt_gpu_main)
set_target_properties(pnt_ohos_renderer PROPERTIES CXX_VISIBILITY_PRESET hidden)
target_link_options(pnt_ohos_renderer PRIVATE -Wl,--exclude-libs,ALL)
target_link_libraries(pnt_ohos_renderer PRIVATE vulkan native_buffer native_window)

# Windows Vulkan ICD requests load this daemon on demand in their own native
# child. Keep it out of the desktop, Direct3D processes.
add_library(pnt_ohos_vulkan SHARED
    host/graphics/vulkan_entry.cpp
    ${POCKETNT_SOURCE}/driver/vulkan/host.cpp
    ${POCKETNT_SOURCE}/driver/vulkan/host_loader.cpp)
set_source_files_properties(${POCKETNT_SOURCE}/driver/vulkan/host.cpp PROPERTIES
    COMPILE_DEFINITIONS main=pocketnt_vulkan_main)
set_target_properties(pnt_ohos_vulkan PROPERTIES CXX_VISIBILITY_PRESET hidden)
target_link_options(pnt_ohos_vulkan PRIVATE -Wl,--exclude-libs,ALL)
target_link_libraries(pnt_ohos_vulkan PRIVATE vulkan native_buffer native_window)

# The optional EGL bridge is loaded only by a guest's Zink renderer child.
add_library(pnt_ohos_zink SHARED EXCLUDE_FROM_ALL
    ${POCKETNT_SOURCE}/driver/wgl/host/opengl_renderer.cpp)
target_include_directories(pnt_ohos_zink PRIVATE "${POCKETNT_SOURCE}/driver/wgl")
set_target_properties(pnt_ohos_zink PROPERTIES CXX_VISIBILITY_PRESET hidden)
target_link_options(pnt_ohos_zink PRIVATE -Wl,--exclude-libs,ALL)
