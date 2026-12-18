cmake_minimum_required(VERSION 3.16)
project(SmallVCM CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(USE_OPENMP "Use OpenMP for multithreaded rendering on CPU" ON)

set(KSLICER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../kernel_slicer" CACHE PATH "kernel_slicer repository (LiteMath, CrossRT)")

include_directories("${KSLICER_DIR}/apps/LiteMath" "${KSLICER_DIR}/apps/LiteScene" "${KSLICER_DIR}/apps")

# CrossRT: ISceneObject with BVH (BVH2Common) and Embree implementations for CPU
set(USE_VULKAN OFF CACHE BOOL "Vulkan implementation of CrossRT (VulkanRTX)")
add_subdirectory("${KSLICER_DIR}/apps/RayTracing" "${CMAKE_CURRENT_BINARY_DIR}/RayTracing")

add_executable(smallvcm src/smallvcm.cpp)
target_link_libraries(smallvcm PRIVATE CrossRT)

if(USE_OPENMP)
  find_package(OpenMP REQUIRED)
  target_link_libraries(smallvcm PRIVATE OpenMP::OpenMP_CXX)
else()
  target_compile_definitions(smallvcm PRIVATE NO_OMP)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(smallvcm PRIVATE -Wall)
endif()
