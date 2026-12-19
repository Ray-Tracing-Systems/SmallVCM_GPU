// Manual Vulkan port of SmallVCM: common host code of the GPU renderers
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <stdexcept>

#include "vk_renderer.h"
#include "vk_utils.h"
#include "vk_buffers.h"
#include "vk_pipeline.h"
#include "builders/cbvh.h"

#include "../src/config.h"

#ifndef SMALLVCM_SHADER_DIR
#define SMALLVCM_SHADER_DIR "shaders"
#endif

static gpu::f3 F3(const Vec3f& v) { return gpu::f3{v.x, v.y, v.z}; }
static gpu::f2 F2(const Vec2f& v) { return gpu::f2{v.x, v.y}; }

static void MatrixColumns(const Mat4f& aMat, gpu::f4 oCols[4]) // Mat4f stores columns
{
  for(int c = 0; c < 4; c++)
    oCols[c] = gpu::f4{aMat.Get(0, c), aMat.Get(1, c), aMat.Get(2, c), aMat.Get(3, c)};
}

//////////////////////////////////////////////////////////////////////////
// Device with ray queries, float atomics and scalar block layout

static vk_utils::VulkanContext g_ctx;
static bool g_ctxIsCreated = false;

static vk_utils::VulkanContext GetContext()
{
  if(g_ctxIsCreated)
    return g_ctx;
  static VkPhysicalDeviceAccelerationStructureFeaturesKHR accelFeatures {};
  static VkPhysicalDeviceRayQueryFeaturesKHR              rayQueryFeatures {};
  static VkPhysicalDeviceBufferDeviceAddressFeatures      addressFeatures {};
  static VkPhysicalDeviceShaderAtomicFloatFeaturesEXT     atomicFeatures {};
  static VkPhysicalDeviceScalarBlockLayoutFeatures        scalarFeatures {};
  accelFeatures.sType                        = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR;
  accelFeatures.accelerationStructure        = VK_TRUE;
  accelFeatures.pNext                        = &rayQueryFeatures;
  rayQueryFeatures.sType                     = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR;
  rayQueryFeatures.rayQuery                  = VK_TRUE;
  rayQueryFeatures.pNext                     = &addressFeatures;
  addressFeatures.sType                      = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES;
  addressFeatures.bufferDeviceAddress        = VK_TRUE;
  addressFeatures.pNext                      = &atomicFeatures;
  atomicFeatures.sType                       = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_ATOMIC_FLOAT_FEATURES_EXT;
  atomicFeatures.shaderBufferFloat32AtomicAdd = VK_TRUE;
  atomicFeatures.pNext                       = &scalarFeatures;
  scalarFeatures.sType                       = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SCALAR_BLOCK_LAYOUT_FEATURES;
  scalarFeatures.scalarBlockLayout           = VK_TRUE;

  vk_utils::VulkanDeviceFeatures features {};
  features.features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
  features.features2.pNext = &accelFeatures;
  features.apiVersion      = VK_API_VERSION_1_2;
  features.extensionNames  = {VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME, VK_KHR_RAY_QUERY_EXTENSION_NAME,
                              VK_KHR_SPIRV_1_4_EXTENSION_NAME, VK_KHR_SHADER_FLOAT_CONTROLS_EXTENSION_NAME,
                              VK_KHR_BUFFER_DEVICE_ADDRESS_EXTENSION_NAME, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME,
                              VK_EXT_SHADER_ATOMIC_FLOAT_EXTENSION_NAME, VK_EXT_SCALAR_BLOCK_LAYOUT_EXTENSION_NAME};
  const bool validation = std::getenv("SMALLVCM_VALIDATION") != nullptr;
  g_ctx = vk_utils::globalContextInit(features, validation, 0);
  g_ctxIsCreated = true;
  return g_ctx;
}

void ReleaseVK()
{
  if(g_ctxIsCreated)
  {
    g_ctx = vk_utils::VulkanContext{}; // release the helpers before the device
    vk_utils::globalContextDestroy();
  }
  g_ctxIsCreated = false;
}

//////////////////////////////////////////////////////////////////////////
// Scene: the original classes are converted to flat arrays

void VkRenderer::ConvertScene(const Scene& aScene)
{
  const GeometryList* list = dynamic_cast<const GeometryList*>(aScene.mGeometry);
  if(list == nullptr)
    throw std::runtime_error("GPU renderers support only GeometryList of triangles and spheres");
  for(const AbstractGeometry* geom : list->mGeometry)
  {
    if(auto tri = dynamic_cast<const Triangle*>(geom))
      m_triangles.push_back(gpu::Triangle{F3(tri->p[0]), F3(tri->p[1]), F3(tri->p[2]), F3(tri->mNormal), tri->matID});
    else if(auto sph = dynamic_cast<const Sphere*>(geom))
      m_spheres.push_back(gpu::Sphere{F3(sph->center), sph->radius, sph->matID});
    else
      throw std::runtime_error("unknown geometry");
  }

  for(int i = 0; i < aScene.GetMaterialCount(); i++)
  {
    const Material& mat = aScene.GetMaterial(i);
    auto it = aScene.mMaterial2Light.find(i);
    m_materials.push_back(gpu::Material{F3(mat.mDiffuseReflectance), F3(mat.mPhongReflectance), mat.mPhongExponent,
                                        F3(mat.mMirrorReflectance), mat.mIOR, it == aScene.mMaterial2Light.end() ? -1 : it->second,
                                        mat.mDiffuseRoughness});
  }

  m_globals.backgroundLight = -1;
  for(int i = 0; i < aScene.GetLightCount(); i++)
  {
    const AbstractLight* light = aScene.GetLightPtr(i);
    gpu::Light l {};
    if(auto area = dynamic_cast<const AreaLight*>(light))
    {
      l.type   = 0;
      l.p0     = F3(area->p0);     l.e1     = F3(area->e1);     l.e2     = F3(area->e2);
      l.frameX = F3(area->mFrame.mX); l.frameY = F3(area->mFrame.mY); l.frameZ = F3(area->mFrame.mZ);
      l.intensity = F3(area->mIntensity);
      l.invArea   = area->mInvArea;
    }
    else if(auto dir = dynamic_cast<const DirectionalLight*>(light))
    {
      l.type   = 1;
      l.frameX = F3(dir->mFrame.mX); l.frameY = F3(dir->mFrame.mY); l.frameZ = F3(dir->mFrame.mZ);
      l.intensity = F3(dir->mIntensity);
    }
    else if(auto point = dynamic_cast<const PointLight*>(light))
    {
      l.type      = 2;
      l.position  = F3(point->mPosition);
      l.intensity = F3(point->mIntensity);
    }
    else if(auto bg = dynamic_cast<const BackgroundLight*>(light))
    {
      l.type      = 3;
      l.intensity = F3(bg->mBackgroundColor * Vec3f(bg->mScale));
      m_globals.backgroundLight = i;
    }
    else if(auto spot = dynamic_cast<const SpotLight*>(light))
    {
      l.type      = 4;
      l.position  = F3(spot->mPosition);
      l.direction = F3(spot->mDirection);
      l.intensity = F3(spot->mIntensity);
      l.cosCutoff = spot->mCosCutoff;
    }
    m_lights.push_back(l);
  }

  const Camera& cam = aScene.mCamera;
  MatrixColumns(cam.mRasterToWorld, m_globals.rasterToWorld);
  MatrixColumns(cam.mWorldToRaster, m_globals.worldToRaster);
  m_globals.camPosition       = F3(cam.mPosition);
  m_globals.imagePlaneDist    = cam.mImagePlaneDist;
  m_globals.camForward        = F3(cam.mForward);
  m_globals.resolution        = F2(cam.mResolution);
  m_globals.sceneCenter       = F3(aScene.mSceneSphere.mSceneCenter);
  m_globals.sceneRadius       = aScene.mSceneSphere.mSceneRadius;
  m_globals.invSceneRadiusSqr = aScene.mSceneSphere.mInvSceneRadiusSqr;
  m_globals.lightCount        = int(m_lights.size());
  m_globals.triangleCount     = int(m_triangles.size());
  m_globals.sphereCount       = int(m_spheres.size());
}

//////////////////////////////////////////////////////////////////////////

VkRenderer::VkRenderer(const Scene& aScene, int aSeed, bool aSoftwareRT) : AbstractRenderer(aScene), m_softwareRT(aSoftwareRT), m_seed(aSeed)
{
  m_ctx        = GetContext();
  m_device     = m_ctx.device;
  m_pixelCount = uint32_t(aScene.mCamera.mResolution.x) * uint32_t(aScene.mCamera.mResolution.y);
  ConvertScene(aScene);

  // empty arrays are not allowed in buffers, the counts are in Globals
  m_globalsBuf   = NewBuffer(sizeof(gpu::Globals), 0);
  m_trianglesBuf = NewBuffer(std::max<size_t>(1, m_triangles.size()) * sizeof(gpu::Triangle), 1);
  m_spheresBuf   = NewBuffer(std::max<size_t>(1, m_spheres.size())   * sizeof(gpu::Sphere),   2);
  m_materialsBuf = NewBuffer(m_materials.size() * sizeof(gpu::Material), 3);
  m_lightsBuf    = NewBuffer(m_lights.size()    * sizeof(gpu::Light),    4);
  m_colorBuf     = NewBuffer(size_t(m_pixelCount) * 3 * sizeof(float),   5);
  m_aovNormalBuf = NewBuffer(size_t(m_pixelCount) * 3 * sizeof(float),   23);
  if(m_softwareRT)
  {
    // BVH of the triangles is built on CPU by the builder of CrossRT (the same as in BVH2CommonRT), traversal is in traversal.slang
    std::vector<float>    vertices;
    std::vector<uint32_t> indices;
    for(const gpu::Triangle& tri : m_triangles)
      for(const gpu::f3& p : {tri.p0, tri.p1, tri.p2})
      {
        vertices.insert(vertices.end(), {p.x, p.y, p.z, 1.f});
        indices.push_back(uint32_t(indices.size()));
      }
    if(!m_triangles.empty())
    {
      auto bvh = cbvh2::BuildBVH(vertices.data(), vertices.size() / 4, 16, indices.data(), indices.size(), cbvh2::BuilderPresetsFromString("cbvh_embree2"));
      m_bvhNodes.resize(bvh.nodes.size() * sizeof(cbvh2::BVHNode));
      memcpy(m_bvhNodes.data(), bvh.nodes.data(), m_bvhNodes.size());
      m_bvhPrims = bvh.indices;
    }
    m_bvhNodesBuf = NewBuffer(m_bvhNodes.size(), 6);
    m_bvhPrimsBuf = NewBuffer(m_bvhPrims.size() * sizeof(uint32_t), 7);
  }
  else
  {
    m_vertexBuf   = NewBuffer(std::max<size_t>(1, m_triangles.size()) * 3 * sizeof(gpu::f3), ~0u);
    m_indexBuf    = NewBuffer(std::max<size_t>(1, m_triangles.size()) * 3 * sizeof(uint32_t), ~0u);
    m_instanceBuf = NewBuffer(sizeof(VkAccelerationStructureInstanceKHR), ~0u);
  }
}

VkRenderer::~VkRenderer()
{
  vkDeviceWaitIdle(m_device);
  for(size_t i = 0; i < m_pipelines.size(); i++)
    vk_utils::destroyPipelineIfExists(m_device, m_pipelines[i], m_layouts[i]);
  m_dsMaker = nullptr;
  if(m_asBuilder)
    m_asBuilder->Destroy();
  m_asBuilder = nullptr;
  for(auto& b : m_buffers)
    vkDestroyBuffer(m_device, b.first, nullptr);
  if(m_memory != VK_NULL_HANDLE)
    vkFreeMemory(m_device, m_memory, nullptr);
  if(m_cmd != VK_NULL_HANDLE)
    vkFreeCommandBuffers(m_device, m_ctx.commandPool, 1, &m_cmd);
}

VkBuffer VkRenderer::NewBuffer(size_t aSize, uint32_t aBinding)
{
  const VkBufferUsageFlags usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                   VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
  VkBuffer buf = vk_utils::createBuffer(m_device, std::max<size_t>(aSize, 16), usage);
  m_buffers.push_back({buf, aBinding});
  return buf;
}

void VkRenderer::BuildAccelStruct()
{
  const uint32_t triCount = uint32_t(m_triangles.size());
  std::vector<gpu::f3>  vertices(triCount * 3);
  std::vector<uint32_t> indices(triCount * 3);
  for(uint32_t i = 0; i < triCount; i++)
  {
    vertices[3 * i + 0] = m_triangles[i].p0;
    vertices[3 * i + 1] = m_triangles[i].p1;
    vertices[3 * i + 2] = m_triangles[i].p2;
    for(int k = 0; k < 3; k++)
      indices[3 * i + k] = 3 * i + k;
  }
  m_ctx.pCopyHelper->UpdateBuffer(m_vertexBuf, 0, vertices.data(), vertices.size() * sizeof(gpu::f3));
  m_ctx.pCopyHelper->UpdateBuffer(m_indexBuf,  0, indices.data(),  indices.size()  * sizeof(uint32_t));

  const uint32_t queueFID = vk_utils::getQueueFamilyIndex(m_ctx.physicalDevice, VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_TRANSFER_BIT);
  m_asBuilder = std::make_unique<vk_rt_utils::AccelStructureBuilderV2>(m_device, m_ctx.physicalDevice, queueFID, m_ctx.computeQueue);
  m_asBuilder->Init(triCount * 3, triCount, triCount, sizeof(gpu::f3));

  MeshInfo mesh {};
  mesh.m_vertNum = triCount * 3;
  mesh.m_indNum  = triCount * 3;
  VkDeviceOrHostAddressConstKHR vertexAddress {}, indexAddress {}, instanceAddress {};
  vertexAddress.deviceAddress   = vk_rt_utils::getBufferDeviceAddress(m_device, m_vertexBuf);
  indexAddress.deviceAddress    = vk_rt_utils::getBufferDeviceAddress(m_device, m_indexBuf);
  instanceAddress.deviceAddress = vk_rt_utils::getBufferDeviceAddress(m_device, m_instanceBuf);
  const uint32_t blas = m_asBuilder->AddBLAS(mesh, sizeof(gpu::f3), vertexAddress, indexAddress);
  m_asBuilder->BuildAllBLAS();

  VkAccelerationStructureInstanceKHR instance {};
  instance.transform.matrix[0][0] = instance.transform.matrix[1][1] = instance.transform.matrix[2][2] = 1.f;
  instance.mask  = 0xFF;
  instance.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
  instance.accelerationStructureReference = m_asBuilder->GetBLASDeviceAddress(blas);
  m_ctx.pCopyHelper->UpdateBuffer(m_instanceBuf, 0, &instance, sizeof(instance));
  m_asBuilder->BuildTLAS(1, instanceAddress);
}

void VkRenderer::Init()
{
  std::vector<VkBuffer> buffers;
  for(auto& b : m_buffers)
    buffers.push_back(b.first);
  m_memory = vk_utils::allocateAndBindWithPadding(m_device, m_ctx.physicalDevice, buffers, VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT);

  m_ctx.pCopyHelper->UpdateBuffer(m_trianglesBuf, 0, m_triangles.data(), m_triangles.size() * sizeof(gpu::Triangle));
  m_ctx.pCopyHelper->UpdateBuffer(m_spheresBuf,   0, m_spheres.data(),   m_spheres.size()   * sizeof(gpu::Sphere));
  m_ctx.pCopyHelper->UpdateBuffer(m_materialsBuf, 0, m_materials.data(), m_materials.size() * sizeof(gpu::Material));
  m_ctx.pCopyHelper->UpdateBuffer(m_lightsBuf,    0, m_lights.data(),    m_lights.size()    * sizeof(gpu::Light));
  std::vector<float> zeros(size_t(m_pixelCount) * 3, 0.f);
  m_ctx.pCopyHelper->UpdateBuffer(m_colorBuf, 0, zeros.data(), zeros.size() * sizeof(float));
  m_ctx.pCopyHelper->UpdateBuffer(m_aovNormalBuf, 0, zeros.data(), zeros.size() * sizeof(float));
  if(m_softwareRT)
  {
    m_ctx.pCopyHelper->UpdateBuffer(m_bvhNodesBuf, 0, m_bvhNodes.data(), m_bvhNodes.size());
    m_ctx.pCopyHelper->UpdateBuffer(m_bvhPrimsBuf, 0, m_bvhPrims.data(), m_bvhPrims.size() * sizeof(uint32_t));
  }
  else
    BuildAccelStruct();

  // one descriptor set with all buffers, it is used by all kernels
  m_dsMaker = std::make_unique<vk_utils::DescriptorMaker>(m_device,
    vk_utils::DescriptorTypesVec{{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 32}, {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1}}, 1);
  m_dsMaker->BindBegin(VK_SHADER_STAGE_COMPUTE_BIT);
  for(auto& b : m_buffers)
    if(b.second != ~0u)
      m_dsMaker->BindBuffer(b.second, b.first);
  if(!m_softwareRT)
    m_dsMaker->BindAccelStruct(6, m_asBuilder->GetTLAS());
  m_dsMaker->BindEnd(&m_ds, &m_dsLayout);

  m_cmd = vk_utils::createCommandBuffer(m_device, m_ctx.commandPool);
}

VkPipeline VkRenderer::Pipeline(const char* aShaderName)
{
  const std::string path = std::string(SMALLVCM_SHADER_DIR) + "/" + aShaderName + (m_softwareRT ? "_sw.spv" : "_hw.spv");
  vk_utils::ComputePipelineMaker maker;
  maker.LoadShader(m_device, path);
  m_layouts.push_back(maker.MakeLayout(m_device, {m_dsLayout}, sizeof(gpu::PushConst)));
  m_pipelines.push_back(maker.MakePipeline(m_device));
  m_layout = m_layouts.back();
  return m_pipelines.back();
}

VkCommandBuffer VkRenderer::BeginIteration()
{
  if(mIterations == 0) // path lengths are set after the constructor
  {
    m_globals.maxPathLength = mMaxPathLength;
    m_globals.minPathLength = mMinPathLength;
    m_ctx.pCopyHelper->UpdateBuffer(m_globalsBuf, 0, &m_globals, sizeof(m_globals));
  }
  vkResetCommandBuffer(m_cmd, 0);
  VkCommandBufferBeginInfo beginInfo {};
  beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  vkBeginCommandBuffer(m_cmd, &beginInfo);
  vkCmdBindDescriptorSets(m_cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_layout, 0, 1, &m_ds, 0, nullptr);
  return m_cmd;
}

void VkRenderer::EndIteration(VkCommandBuffer aCmd)
{
  vkEndCommandBuffer(aCmd);
  vk_utils::executeCommandBufferNow(aCmd, m_ctx.computeQueue, m_device);
  mIterations++;
}

void VkRenderer::Dispatch(VkCommandBuffer aCmd, VkPipeline aPipeline, uint32_t aThreads, const gpu::PushConst& aPc)
{
  gpu::PushConst pc = aPc;
  pc.count = aThreads;
  vkCmdBindPipeline(aCmd, VK_PIPELINE_BIND_POINT_COMPUTE, aPipeline);
  vkCmdPushConstants(aCmd, m_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
  vkCmdDispatch(aCmd, (aThreads + 255) / 256, 1, 1);
}

void VkRenderer::Barrier(VkCommandBuffer aCmd)
{
  VkMemoryBarrier barrier {};
  barrier.sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
  barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
  vkCmdPipelineBarrier(aCmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
}

void VkRenderer::GetFramebuffer(Framebuffer& oFramebuffer)
{
  std::vector<float> color(size_t(m_pixelCount) * 3);
  m_ctx.pCopyHelper->ReadBuffer(m_colorBuf, 0, color.data(), color.size() * sizeof(float));
  oFramebuffer.Setup(mScene.mCamera.mResolution);
  const int resX = int(mScene.mCamera.mResolution.x);
  for(uint32_t i = 0; i < m_pixelCount; i++)
    oFramebuffer.AddColor(Vec2f(float(i % resX) + 0.5f, float(i / resX) + 0.5f), Vec3f(color[3 * i], color[3 * i + 1], color[3 * i + 2]));
  if(mIterations > 0)
    oFramebuffer.Scale(1.f / mIterations);
}

void VkRenderer::GetAovNormal(Framebuffer& oFramebuffer)
{
  std::vector<float> normal(size_t(m_pixelCount) * 3);
  m_ctx.pCopyHelper->ReadBuffer(m_aovNormalBuf, 0, normal.data(), normal.size() * sizeof(float));
  oFramebuffer.Setup(mScene.mCamera.mResolution);
  const int resX = int(mScene.mCamera.mResolution.x);
  for(uint32_t i = 0; i < m_pixelCount; i++)
    oFramebuffer.AddColor(Vec2f(float(i % resX) + 0.5f, float(i / resX) + 0.5f), Vec3f(normal[3 * i], normal[3 * i + 1], normal[3 * i + 2]));
  if(mIterations > 0)
    oFramebuffer.Scale(1.f / mIterations);
}

//////////////////////////////////////////////////////////////////////////
// Path tracer: one kernel per iteration

static constexpr size_t PT_PATH_STATE_SIZE = 20 * sizeof(float); // struct PathState of pathtracer_common.slang
static constexpr size_t ISECT_SIZE         = 6 * sizeof(float);  // struct Isect of scene.slang
static constexpr size_t RAY_SIZE           = 7 * sizeof(float);  // struct Ray of scene.slang

class PathTracerVK : public VkRenderer
{
public:
  PathTracerVK(const Scene& aScene, int aSeed, bool aSoftwareRT, bool aWave, bool aPersistent) : VkRenderer(aScene, aSeed, aSoftwareRT),
    m_wave(aWave), m_persistent(aPersistent && !aWave)
  {
    if(m_wave) // state of paths between the kernels
    {
      NewBuffer(m_pixelCount * PT_PATH_STATE_SIZE, 8);
      NewBuffer(m_pixelCount * ISECT_SIZE, 9);
      NewBuffer(m_pixelCount * sizeof(uint32_t), 10);
      NewBuffer(m_pixelCount * sizeof(uint32_t), 11);
    }
    Init();
    if(m_wave)
    {
      m_generate = Pipeline("pt_generate");
      m_trace    = Pipeline("pt_trace");
      m_bounce   = Pipeline("pt_bounce");
      m_addColor = Pipeline("pt_add_color");
    }
    else
      m_kernel = Pipeline(m_persistent ? "pathtracer_p" : "pathtracer");
    if(m_persistent) // a pass gives a sample of every pixel in each thread of a subgroup
    {
      VkPhysicalDeviceSubgroupProperties subgroup {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
      VkPhysicalDeviceProperties2 props {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &subgroup};
      vkGetPhysicalDeviceProperties2(m_ctx.physicalDevice, &props);
      m_samplesPerPass = subgroup.subgroupSize;
    }
  }
  void RunIteration(int aIteration) override
  {
    if(aIteration % int(m_samplesPerPass) != 0) // the iteration was computed by the previous pass
    {
      mIterations++;
      return;
    }
    VkCommandBuffer cmd = BeginIteration();
    gpu::PushConst pc {};
    pc.iteration = uint32_t(aIteration);
    pc.seed      = uint32_t(m_seed);
    if(m_wave)
    {
      Dispatch(cmd, m_generate, m_pixelCount, pc);
      Barrier(cmd);
      for(uint32_t depth = 0; depth < mMaxPathLength; depth++) // a path has at most mMaxPathLength segments
      {
        Dispatch(cmd, m_trace, m_pixelCount, pc);
        Barrier(cmd);
        Dispatch(cmd, m_bounce, m_pixelCount, pc);
        Barrier(cmd);
      }
      Dispatch(cmd, m_addColor, m_pixelCount, pc);
    }
    else
      Dispatch(cmd, m_kernel, m_pixelCount, pc);
    EndIteration(cmd);
  }
private:
  bool       m_wave, m_persistent;
  uint32_t   m_samplesPerPass = 1;
  VkPipeline m_kernel, m_generate, m_trace, m_bounce, m_addColor;
};

//////////////////////////////////////////////////////////////////////////
// VertexCM: light paths, hash grid, camera paths (several kernels per iteration)

static constexpr size_t LIGHT_VERTEX_SIZE = 31 * sizeof(float); // struct LightVertex of vertexcm.slang (BSDF has 21 words)
static constexpr uint32_t SCAN_BLOCK      = 1024;               // elements per group of scan_blocks (hashgrid.slang)
static constexpr size_t LIGHT_PATH_STATE_SIZE  = 18 * sizeof(float); // struct LightPathState of vcm_light_common.slang
static constexpr size_t CAMERA_PATH_STATE_SIZE = 20 * sizeof(float); // struct CameraPathState of vcm_camera_common.slang

class VertexCMVK : public VkRenderer
{
public:
  VertexCMVK(const Scene& aScene, VertexCM::AlgorithmType aAlgorithm, float aRadiusFactor, float aRadiusAlpha, int aSeed,
             bool aSoftwareRT, bool aWave, uint32_t aMaxPathLength) : VkRenderer(aScene, aSeed, aSoftwareRT), m_algorithm(aAlgorithm),
             m_wave(aWave), m_maxPathLength(aMaxPathLength)
  {
    // the same check of materials as in VertexCM: PPM cannot handle materials mixing specular and non-specular BSDFs
    if(m_algorithm == VertexCM::kPpm)
      for(int i = 0; i < aScene.GetMaterialCount(); ++i)
      {
        const Material &mat = aScene.GetMaterial(i);
        const bool hasNonSpecular = (mat.mDiffuseReflectance.Max() > 0) || (mat.mPhongReflectance.Max() > 0);
        const bool hasSpecular    = (mat.mMirrorReflectance.Max() > 0) || (mat.mIOR > 0);
        if(hasNonSpecular && hasSpecular)
        {
          printf("*WARNING* PPM cannot handle materials mixing specular and non-specular BSDFs, switching to BPM\n");
          m_algorithm = VertexCM::kBpm;
          break;
        }
      }
    m_baseRadius  = aRadiusFactor * aScene.mSceneSphere.mSceneRadius;
    m_radiusAlpha = aRadiusAlpha;

    // light vertices are stored at all but the last vertex of a light path
    m_maxLightVertices = std::max(aMaxPathLength, 2u) - 1;
    m_cellCount        = m_pixelCount; // the number of cells is somewhat arbitrary, but seems to work ok
    const size_t slots = size_t(m_pixelCount) * m_maxLightVertices;
    NewBuffer(slots * LIGHT_VERTEX_SIZE,   8);
    NewBuffer(slots * sizeof(float) * 4, 9);
    NewBuffer(m_pixelCount * sizeof(uint32_t), 10);
    NewBuffer(m_cellCount  * sizeof(int),  11);
    NewBuffer(slots * sizeof(uint32_t),    12);
    NewBuffer(6 * sizeof(uint32_t),        13);
    NewBuffer(((m_cellCount + SCAN_BLOCK - 1) / SCAN_BLOCK) * sizeof(int), 14);
    if(m_wave) // state of light paths between the kernels
    {
      NewBuffer(m_pixelCount * LIGHT_PATH_STATE_SIZE, 15);
      NewBuffer(m_pixelCount * RAY_SIZE, 16);
      NewBuffer(m_pixelCount * ISECT_SIZE, 17);
      NewBuffer(m_pixelCount * sizeof(uint32_t), 18);
      NewBuffer(m_pixelCount * CAMERA_PATH_STATE_SIZE, 19); // state of camera paths
      NewBuffer(m_pixelCount * RAY_SIZE, 20);
      NewBuffer(m_pixelCount * ISECT_SIZE, 21);
      NewBuffer(m_pixelCount * sizeof(uint32_t), 22);
    }
    Init();
    if(m_wave)
    {
      m_lightGenerate = Pipeline("light_generate");
      m_lightTrace    = Pipeline("light_trace");
      m_lightHit      = Pipeline("light_hit");
      m_cameraGenerate = Pipeline("camera_generate");
      m_cameraTrace    = Pipeline("camera_trace");
      m_cameraHit      = Pipeline("camera_hit");
      m_cameraAddColor = Pipeline("camera_add_color");
    }
    else
    {
      m_light  = Pipeline("vcm_light");
      m_camera = Pipeline("vcm_camera");
    }
    m_gridClear  = Pipeline("grid_clear");
    m_gridBBox   = Pipeline("grid_bbox");
    m_gridCount  = Pipeline("grid_count");
    m_gridFill   = Pipeline("grid_fill");
    m_scanBlocks = Pipeline("scan_blocks");
    m_scanSums   = Pipeline("scan_sums");
    m_scanAdd    = Pipeline("scan_add");
  }

  void RunIteration(int aIteration) override
  {
    const bool useVM = m_algorithm == VertexCM::kPpm || m_algorithm == VertexCM::kBpm || m_algorithm == VertexCM::kVcm;
    const bool useVC = m_algorithm == VertexCM::kBpt || m_algorithm == VertexCM::kVcm;
    const float lightSubPathCount = float(m_pixelCount);

    // Setup our radius, 1st iteration has aIteration == 0, thus offset
    float radius = m_baseRadius / std::pow(float(aIteration + 1), 0.5f * (1 - m_radiusAlpha));
    radius = std::max(radius, 1e-7f);
    const float radiusSqr = radius * radius;
    const float etaVCM    = (PI_F * radiusSqr) * lightSubPathCount;

    gpu::PushConst pc {};
    pc.iteration         = uint32_t(aIteration);
    pc.seed              = uint32_t(m_seed);
    pc.algorithm         = uint32_t(m_algorithm);
    pc.radiusSqr         = radiusSqr;
    pc.vmNormalization   = 1.f / (radiusSqr * PI_F * lightSubPathCount);
    pc.misVmWeightFactor = useVM ? etaVCM : 0.f;
    pc.misVcWeightFactor = useVC ? 1.f / etaVCM : 0.f;
    pc.lightSubPathCount = lightSubPathCount;
    pc.maxLightVertices  = m_maxLightVertices;
    pc.cellCount         = m_cellCount;

    const uint32_t slots = m_pixelCount * m_maxLightVertices;
    VkCommandBuffer cmd = BeginIteration();
    if(m_wave)
    {
      Dispatch(cmd, m_lightGenerate, m_pixelCount, pc);
      Barrier(cmd);
      for(uint32_t depth = 0; depth < m_maxPathLength; depth++)
      {
        Dispatch(cmd, m_lightTrace, m_pixelCount, pc);
        Barrier(cmd);
        Dispatch(cmd, m_lightHit, m_pixelCount, pc);
        Barrier(cmd);
      }
    }
    else
      Dispatch(cmd, m_light, m_pixelCount, pc);
    Barrier(cmd);
    if(useVM)
    {
      Dispatch(cmd, m_gridClear, m_cellCount, pc);
      Barrier(cmd);
      Dispatch(cmd, m_gridBBox, slots, pc);
      Barrier(cmd);
      Dispatch(cmd, m_gridCount, slots, pc);
      Barrier(cmd);
      Dispatch(cmd, m_scanBlocks, ((m_cellCount + SCAN_BLOCK - 1) / SCAN_BLOCK) * 256, pc);
      Barrier(cmd);
      Dispatch(cmd, m_scanSums, 256, pc);
      Barrier(cmd);
      Dispatch(cmd, m_scanAdd, m_cellCount, pc);
      Barrier(cmd);
      Dispatch(cmd, m_gridFill, slots, pc);
      Barrier(cmd);
    }
    if(m_algorithm != VertexCM::kLightTrace && m_wave)
    {
      Dispatch(cmd, m_cameraGenerate, m_pixelCount, pc);
      Barrier(cmd);
      for(uint32_t depth = 0; depth < m_maxPathLength; depth++)
      {
        Dispatch(cmd, m_cameraTrace, m_pixelCount, pc);
        Barrier(cmd);
        Dispatch(cmd, m_cameraHit, m_pixelCount, pc);
        Barrier(cmd);
      }
      Dispatch(cmd, m_cameraAddColor, m_pixelCount, pc);
    }
    else if(m_algorithm != VertexCM::kLightTrace)
      Dispatch(cmd, m_camera, m_pixelCount, pc);
    EndIteration(cmd);
  }

private:
  VertexCM::AlgorithmType m_algorithm;
  bool     m_wave;
  uint32_t m_maxPathLength;
  VkPipeline m_lightGenerate, m_lightTrace, m_lightHit, m_cameraGenerate, m_cameraTrace, m_cameraHit, m_cameraAddColor;
  float    m_baseRadius, m_radiusAlpha;
  uint32_t m_maxLightVertices, m_cellCount;
  VkPipeline m_light, m_camera, m_gridClear, m_gridBBox, m_gridCount, m_gridFill, m_scanBlocks, m_scanSums, m_scanAdd;
};

AbstractRenderer* CreateRendererVK(const Config& aConfig, int aSeed)
{
  const Scene& scene = *aConfig.mScene;
  switch(aConfig.mAlgorithm)
  {
  case Config::kPathTracing:
    return new PathTracerVK(scene, aSeed, aConfig.mGpuSoftwareRT, aConfig.mGpuWave, aConfig.mGpuPersistent);
  case Config::kProgressivePhotonMapping:
    return new VertexCMVK(scene, VertexCM::kPpm, aConfig.mRadiusFactor, aConfig.mRadiusAlpha, aSeed, aConfig.mGpuSoftwareRT, aConfig.mGpuWave, aConfig.mMaxPathLength);
  case Config::kBidirectionalPhotonMapping:
    return new VertexCMVK(scene, VertexCM::kBpm, aConfig.mRadiusFactor, aConfig.mRadiusAlpha, aSeed, aConfig.mGpuSoftwareRT, aConfig.mGpuWave, aConfig.mMaxPathLength);
  case Config::kLightTracing:
    return new VertexCMVK(scene, VertexCM::kLightTrace, aConfig.mRadiusFactor, aConfig.mRadiusAlpha, aSeed, aConfig.mGpuSoftwareRT, aConfig.mGpuWave, aConfig.mMaxPathLength);
  case Config::kBidirectionalPathTracing:
    return new VertexCMVK(scene, VertexCM::kBpt, aConfig.mRadiusFactor, aConfig.mRadiusAlpha, aSeed, aConfig.mGpuSoftwareRT, aConfig.mGpuWave, aConfig.mMaxPathLength);
  case Config::kVertexConnectionMerging:
    return new VertexCMVK(scene, VertexCM::kVcm, aConfig.mRadiusFactor, aConfig.mRadiusAlpha, aSeed, aConfig.mGpuSoftwareRT, aConfig.mGpuWave, aConfig.mMaxPathLength);
  default:
    printf("\nThe algorithm is not ported to GPU\n");
    exit(2);
  }
}
