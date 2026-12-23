# SPDX-License-Identifier: GPL-2.0-or-later
# Build the same command processor, shader compiler, texture cache, and video
# driver on the device and the Apple Silicon test host. UIKit owns the window.
if(NOT APPLE OR NOT IS_DIRECTORY "${MOBILE_DEPS}" OR NOT IS_DIRECTORY "${RECOMP}")
    message(FATAL_ERROR "Use packaging/ios/play.py with the pinned dependencies")
endif()
set(MOBILE "${CMAKE_CURRENT_LIST_DIR}")
set(VK_DIR "${MOBILE_DEPS}/mvk-ios/MoltenVK/MoltenVK/include")
set(ZYDIS "${RECOMP}/ZydisSource")
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_FUZZERS OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
add_subdirectory(third_party/miniz EXCLUDE_FROM_ALL)
file(GLOB BOOST_HEADERS "${MOBILE_DEPS}/boost/libs/*/include"
                        "${MOBILE_DEPS}/boost/libs/numeric/*/include")
list(FILTER SHIM_SOURCES EXCLUDE REGEX "/(window|gow3_overlay|gow3_perf_stats)\\.cpp$")
list(FILTER VIDEO_CORE EXCLUDE REGEX "/vk_swapchain\\.cpp$")
add_library(gow3_mobile STATIC ${VIDEO_CORE} ${RECOMPILER} ${COMMON} ${SHIM_SOURCES}
    shadps4/core/libraries/gnmdriver/gnmdriver.cpp
    shadps4/core/libraries/videoout/driver.cpp shadps4/core/libraries/videoout/video_out.cpp
    shadps4/core/libraries/kernel/equeue.cpp
    shadps4/video_core/renderer_vulkan/vk_metalfx.mm
    shadps4/video_core/renderer_vulkan/vk_metal_display_link.mm
    "${MOBILE}/MetalOutput.mm" "${MOBILE}/MobileWindow.cpp"
    "${MOBILE_DEPS}/fmt/src/format.cc" "${MOBILE_DEPS}/xxhash/xxhash.c")
add_dependencies(gow3_mobile host_shaders)
target_include_directories(gow3_mobile PRIVATE shim shadps4 ${SHADER_INCLUDE}
    third_party/gcn/include third_party/half/include third_party/magic_enum/include
    third_party/magic_enum/include/magic_enum "${VK_DIR}" "${MOBILE_DEPS}/fmt/include"
    "${MOBILE_DEPS}/vma/include" "${MOBILE_DEPS}/robin/include" "${MOBILE_DEPS}/xxhash"
    "${MOBILE_DEPS}/ffmpeg" "${MOBILE_DEPS}/ff-${MOBILE_SDK}"
    "${ZYDIS}/include" "${ZYDIS}/dependencies/zycore/include" ${BOOST_HEADERS})
target_link_libraries(gow3_mobile PRIVATE miniz sirit)
target_compile_definitions(gow3_mobile PRIVATE BOOST_ASIO_STANDALONE NDEBUG
    _LIBCPP_ENABLE_EXPERIMENTAL GOW3_IOS_PLAY=1 ZYDIS_STATIC_BUILD ZYCORE_STATIC_BUILD)
target_compile_options(gow3_mobile PRIVATE -Wno-deprecated-declarations -Wno-missing-field-initializers
    "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc;-std=c++23>"
    "$<$<COMPILE_LANGUAGE:OBJCXX>:-include;${CMAKE_CURRENT_SOURCE_DIR}/shim/gow3_arm64_compat.h>")
target_precompile_headers(gow3_mobile PRIVATE
    "$<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/shim/gow3_arm64_compat.h>")
target_precompile_headers(gow3_mobile PRIVATE
    "$<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/shadps4/video_core/renderer_vulkan/vk_common.h>")
set_source_files_properties(shadps4/video_core/renderer_vulkan/vk_platform.cpp
    "${MOBILE_DEPS}/fmt/src/format.cc" PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
