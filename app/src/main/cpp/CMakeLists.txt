cmake_minimum_required(VERSION 3.22.1)
project(sr_demo LANGUAGES CXX)
set(ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../..")
add_library(wgpu_native SHARED IMPORTED)
set_target_properties(wgpu_native PROPERTIES IMPORTED_NO_SONAME TRUE IMPORTED_LOCATION "${ROOT}/third_party/wgpu_native_android/lib/libwgpu_native.so")
add_library(sr_demo SHARED native_bridge.cpp common/asset_provider.cpp demo/alignment.cpp demo/process.cpp demo/gpu_render.cpp pipeline/burst_alignment.cpp pipeline/alignment_proxy_internal.cpp
 pipeline/google_mgc_inference.cpp pipeline/google_mgc_tone.cpp
 jsfr/jsfr_graph.cpp jsfr/classic_graph.cpp jsfr/classic_tables.cpp)
target_compile_features(sr_demo PRIVATE cxx_std_17)
target_compile_options(sr_demo PRIVATE -O3 -Wall -Wextra -ffp-contract=off -fvisibility=hidden -fvisibility-inlines-hidden)
target_include_directories(sr_demo PRIVATE "${CMAKE_CURRENT_LIST_DIR}" "${ROOT}/third_party/wgpu_native_android/include")
target_link_libraries(sr_demo PRIVATE wgpu_native android log jnigraphics vulkan)
target_link_options(sr_demo PRIVATE "-Wl,--exclude-libs,ALL" "-Wl,-z,max-page-size=16384" "-Wl,-z,relro" "-Wl,-z,now")
