cmake_minimum_required(VERSION 3.16)
project(SmallVCM CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(USE_OPENMP "Use OpenMP for multithreaded rendering on CPU" ON)
option(LEGACY_RNG "Use TEA-based random number generator instead of std::mt19937_64" OFF)

add_executable(smallvcm src/smallvcm.cpp)

if(USE_OPENMP)
  find_package(OpenMP REQUIRED)
  target_link_libraries(smallvcm PRIVATE OpenMP::OpenMP_CXX)
else()
  target_compile_definitions(smallvcm PRIVATE NO_OMP)
endif()

if(LEGACY_RNG)
  target_compile_definitions(smallvcm PRIVATE LEGACY_RNG)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(smallvcm PRIVATE -Wall)
endif()
