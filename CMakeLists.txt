cmake_minimum_required(VERSION 3.16)
project(SmallVCM C CXX)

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

# Manual Vulkan port (vk/): smallvcm_vk renders on GPU with --gpu (ray queries) and --gpu-sw (BVH traversal in shaders).
# Only libraries of kernel_slicer are used: vkutils (Vulkan helpers, acceleration structures) and volk.
option(SMALLVCM_VK "Build smallvcm_vk, the manual Vulkan port" OFF)
set(KSLICER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../kernel_slicer" CACHE PATH "kernel_slicer repository (vkutils, volk)")

if(SMALLVCM_VK)
  enable_language(C)
  find_package(Vulkan REQUIRED)
  find_program(SLANGC slangc REQUIRED)
  set(VKUTILS "${KSLICER_DIR}/apps/vkutils")
  add_subdirectory("${KSLICER_DIR}/apps/volk" "${CMAKE_CURRENT_BINARY_DIR}/volk")
  add_library(smallvcm_vkutils STATIC
    ${VKUTILS}/vk_utils.cpp ${VKUTILS}/vk_copy.cpp ${VKUTILS}/vk_buffers.cpp ${VKUTILS}/vk_context.cpp
    ${VKUTILS}/vk_alloc_simple.cpp ${VKUTILS}/vk_pipeline.cpp ${VKUTILS}/vk_descriptor_sets.cpp
    ${VKUTILS}/vk_images.cpp ${VKUTILS}/ray_tracing/vk_rt_utils.cpp)
  target_include_directories(smallvcm_vkutils PUBLIC ${VKUTILS} "${KSLICER_DIR}/apps/volk" "${KSLICER_DIR}/apps/LiteMath" ${Vulkan_INCLUDE_DIRS})
  target_compile_definitions(smallvcm_vkutils PUBLIC USE_VOLK)
  target_link_libraries(smallvcm_vkutils PUBLIC volk::volk ${CMAKE_DL_LIBS})

  # CrossRT without Vulkan: only its BVH builder is used (software ray tracing builds the BVH on CPU)
  set(USE_VULKAN OFF CACHE BOOL "" FORCE)
  add_subdirectory("${KSLICER_DIR}/apps/RayTracing" "${CMAKE_CURRENT_BINARY_DIR}/RayTracing")
  target_include_directories(CrossRT PUBLIC "${KSLICER_DIR}/apps/RayTracing" "${KSLICER_DIR}/apps/LiteMath")

  # shaders: <kernel>_hw.spv (ray queries) and <kernel>_sw.spv (USE_SW_RT)
  set(SHADER_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
  file(GLOB SHADER_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/vk/shaders/*.slang")
  # <file>:<entry point>; the kernel is named after the file for 'main' and after the entry point otherwise
  set(SHADER_KERNELS pathtracer:main pathtracer_p:main pathtracer_wave:pt_generate pathtracer_wave:pt_trace
      pathtracer_wave:pt_bounce pathtracer_wave:pt_add_color vcm_light:main vcm_light_wave:light_generate
      vcm_light_wave:light_trace vcm_light_wave:light_hit vcm_camera_wave:camera_generate vcm_camera_wave:camera_trace
      vcm_camera_wave:camera_hit vcm_camera_wave:camera_add_color vcm_camera:main hashgrid:grid_clear hashgrid:grid_bbox
      hashgrid:grid_count hashgrid:grid_fill hashgrid:scan_blocks hashgrid:scan_sums hashgrid:scan_add)
  set(SPV_FILES "")
  foreach(item ${SHADER_KERNELS})
    string(REPLACE ":" ";" pair ${item})
    list(GET pair 0 file)
    list(GET pair 1 entry)
    set(kernel ${entry})
    if(entry STREQUAL "main")
      set(kernel ${file})
    endif()
    foreach(variant hw sw)
      set(defs "")
      if(variant STREQUAL "sw")
        set(defs "-DUSE_SW_RT")
      endif()
      set(spv "${SHADER_DIR}/${kernel}_${variant}.spv")
      add_custom_command(OUTPUT ${spv}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${SHADER_DIR}
        COMMAND ${SLANGC} "${CMAKE_CURRENT_SOURCE_DIR}/vk/shaders/${file}.slang" -entry ${entry} -stage compute -target spirv
                -profile spirv_1_5 -capability spvRayQueryKHR -fvk-use-scalar-layout -O3 ${defs} -o ${spv}
        DEPENDS ${SHADER_INCLUDES} VERBATIM)
      list(APPEND SPV_FILES ${spv})
    endforeach()
  endforeach()
  add_custom_target(smallvcm_shaders ALL DEPENDS ${SPV_FILES})

  # LiteScene: loading of scenes with meshes (OBJ, Hydra XML), host code only
  set(LITESCENE "${KSLICER_DIR}/apps/LiteScene")
  add_library(smallvcm_litescene STATIC
    ${LITESCENE}/hydraxml.cpp ${LITESCENE}/cmesh4.cpp ${LITESCENE}/mesh_load_obj.cpp
    ${LITESCENE}/3rd_party/pugixml.cpp ${LITESCENE}/3rd_party/tinyexr/miniz.c)
  target_include_directories(smallvcm_litescene PUBLIC ${LITESCENE} "${KSLICER_DIR}/apps/LiteMath" "${KSLICER_DIR}/apps")

  add_executable(smallvcm_vk src/smallvcm.cpp)
  target_compile_definitions(smallvcm_vk PRIVATE SMALLVCM_VK SMALLVCM_SHADER_DIR="${SHADER_DIR}")
  target_link_libraries(smallvcm_vk PRIVATE smallvcm_vkutils CrossRT smallvcm_litescene)
  add_dependencies(smallvcm_vk smallvcm_shaders)
  if(USE_OPENMP)
    target_link_libraries(smallvcm_vk PRIVATE OpenMP::OpenMP_CXX)
  endif()
endif()
