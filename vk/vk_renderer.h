// Manual Vulkan port of SmallVCM (without kernel_slicer): host side.
// The scene is copied to GPU buffers whose layout is the same as in vk/shaders/scene.slang.
#pragma once
#include <vector>
#include <string>
#include <cstdint>

#include "vk_context.h"
#include "vk_descriptor_sets.h"
#include "ray_tracing/vk_rt_utils.h"
#include <memory>

#include "../src/renderer.h"

struct Config;

namespace gpu
{
  struct f2 { float x, y; };
  struct f3 { float x, y, z; };
  struct f4 { float x, y, z, w; };

  struct Globals
  {
    f4       rasterToWorld[4];
    f4       worldToRaster[4];
    f3       camPosition;
    float    imagePlaneDist;
    f3       camForward;
    float    pad0;
    f2       resolution;
    f3       sceneCenter;
    float    sceneRadius;
    float    invSceneRadiusSqr;
    int      lightCount;
    int      backgroundLight;
    int      triangleCount;
    int      sphereCount;
    uint32_t maxPathLength;
    uint32_t minPathLength;
  };

  struct Triangle { f3 p0, p1, p2, normal; int matID; };
  struct Sphere   { f3 center; float radius; int matID; };
  struct Material { f3 diffuse; f3 phong; float phongExponent; f3 mirror; float ior; int lightID; float diffuseRoughness; };
  struct Light    { int type; f3 p0, e1, e2, frameX, frameY, frameZ, intensity; float invArea; f3 position; f3 direction; float cosCutoff; };

  struct PushConst
  {
    uint32_t iteration;
    uint32_t seed;
    uint32_t algorithm;
    float    radiusSqr;
    float    vmNormalization;
    float    misVmWeightFactor;
    float    misVcWeightFactor;
    float    lightSubPathCount;
    uint32_t maxLightVertices;
    uint32_t cellCount;
    uint32_t count;
  };
}

// Common part of the GPU renderers: scene buffers, acceleration structure, descriptor set, pipelines
class VkRenderer : public AbstractRenderer
{
public:
  VkRenderer(const Scene& aScene, int aSeed, bool aSoftwareRT);
  ~VkRenderer() override;
  void GetFramebuffer(Framebuffer& oFramebuffer) override;
  void GetAovNormal(Framebuffer& oFramebuffer) override;

protected:
  // buffers are created by the constructors of the renderers, memory is allocated in Init()
  VkBuffer   NewBuffer(size_t aSize, uint32_t aBinding);
  void       Init();
  VkPipeline Pipeline(const char* aShaderName);
  void       Dispatch(VkCommandBuffer aCmd, VkPipeline aPipeline, uint32_t aThreads, const gpu::PushConst& aPc);
  static void Barrier(VkCommandBuffer aCmd);
  VkCommandBuffer BeginIteration();
  void       EndIteration(VkCommandBuffer aCmd);

  vk_utils::VulkanContext m_ctx;
  VkDevice   m_device = VK_NULL_HANDLE;
  bool       m_softwareRT;
  int        m_seed;
  uint32_t   m_pixelCount;

  std::vector<gpu::Triangle> m_triangles;
  std::vector<gpu::Sphere>   m_spheres;
  std::vector<gpu::Material> m_materials;
  std::vector<gpu::Light>    m_lights;
  gpu::Globals               m_globals {};

  VkBuffer m_globalsBuf, m_trianglesBuf, m_spheresBuf, m_materialsBuf, m_lightsBuf, m_colorBuf, m_aovNormalBuf;
  VkBuffer m_vertexBuf = VK_NULL_HANDLE, m_indexBuf = VK_NULL_HANDLE, m_instanceBuf = VK_NULL_HANDLE;   // hardware RT
  VkBuffer m_bvhNodesBuf = VK_NULL_HANDLE, m_bvhPrimsBuf = VK_NULL_HANDLE;                              // software RT

private:
  void ConvertScene(const Scene& aScene);
  void BuildAccelStruct();
  std::vector<uint8_t>  m_bvhNodes;   // cbvh2::BVHNode
  std::vector<uint32_t> m_bvhPrims;

  std::vector<std::pair<VkBuffer, uint32_t>> m_buffers;   // buffer, binding (or ~0u)
  VkDeviceMemory        m_memory   = VK_NULL_HANDLE;
  std::unique_ptr<vk_rt_utils::AccelStructureBuilderV2> m_asBuilder;
  std::unique_ptr<vk_utils::DescriptorMaker> m_dsMaker;
  VkDescriptorSetLayout m_dsLayout = VK_NULL_HANDLE;
  VkDescriptorSet       m_ds       = VK_NULL_HANDLE;
  std::vector<VkPipeline>       m_pipelines;
  std::vector<VkPipelineLayout> m_layouts;
  VkPipelineLayout      m_layout   = VK_NULL_HANDLE;    // layout of the last created pipeline (all are the same)
  VkCommandBuffer       m_cmd      = VK_NULL_HANDLE;
};

AbstractRenderer* CreateRendererVK(const Config& aConfig, int aSeed);
void ReleaseVK();
