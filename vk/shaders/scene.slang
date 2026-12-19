// Scene data of SmallVCM on GPU: buffers, camera, random numbers, ray casting.
// The layout of the structures is the same as in vk/vk_scene.h (scalar layout, -fvk-use-scalar-layout).

static const float PI_F       = 3.14159265358979f;
static const float INV_PI_F   = 1.f / PI_F;
static const float EPS_COSINE = 1e-6f;
static const float EPS_RAY    = 1e-3f;
static const float INF_DIST   = 1e36f;

struct Globals
{
    float4 rasterToWorld[4]; // columns of the matrix
    float4 worldToRaster[4];
    float3 camPosition;
    float  imagePlaneDist;
    float3 camForward;
    float  pad0;
    float2 resolution;
    float3 sceneCenter;      // scene sphere
    float  sceneRadius;
    float  invSceneRadiusSqr;
    int    lightCount;
    int    backgroundLight;  // index of the background light or -1
    int    triangleCount;
    int    sphereCount;
    uint   maxPathLength;
    uint   minPathLength;
};

struct Triangle { float3 p0; float3 p1; float3 p2; float3 normal; int matID; };
struct Sphere   { float3 center; float radius; int matID; };

struct Material
{
    float3 diffuse;
    float3 phong;
    float  phongExponent;
    float3 mirror;
    float  ior;
    int    lightID;          // light of an emitting material or -1
    float  diffuseRoughness; // Oren-Nayar roughness (sigma, radians), 0 ~ Lambert
};

static const int LIGHT_AREA        = 0;
static const int LIGHT_DIRECTIONAL = 1;
static const int LIGHT_POINT       = 2;
static const int LIGHT_BACKGROUND  = 3;
static const int LIGHT_SPOT        = 4;

struct Light
{
    int    type;
    float3 p0;               // area light: triangle p0, e1, e2
    float3 e1;
    float3 e2;
    float3 frameX;           // frame of area and directional lights
    float3 frameY;
    float3 frameZ;
    float3 intensity;        // background: color * scale
    float  invArea;
    float3 position;         // point and spot lights
    float3 direction;        // spot light: axis of the cone
    float  cosCutoff;        // spot light: cosine of the half-angle of the cone
};

// iteration constants
struct PushConst
{
    uint  iteration;
    uint  seed;
    uint  algorithm;         // ALG_* of vertexcm.slang
    float radiusSqr;
    float vmNormalization;
    float misVmWeightFactor;
    float misVcWeightFactor;
    float lightSubPathCount;
    uint  maxLightVertices;  // per light path
    uint  cellCount;
    uint  count;             // number of threads of a 1D kernel
};

[[vk::binding(0, 0)]] StructuredBuffer<Globals>   gGlobals;
[[vk::binding(1, 0)]] StructuredBuffer<Triangle>  gTriangles;
[[vk::binding(2, 0)]] StructuredBuffer<Sphere>    gSpheres;
[[vk::binding(3, 0)]] StructuredBuffer<Material>  gMaterials;
[[vk::binding(4, 0)]] StructuredBuffer<Light>     gLights;
[[vk::binding(5, 0)]] RWStructuredBuffer<float>   gColor;     // r, g, b of each pixel
[[vk::binding(23, 0)]] RWStructuredBuffer<float>  gAovNormal; // x, y, z of the normal at the first hit of camera paths
[[vk::push_constant]] PushConst pc;

//////////////////////////////////////////////////////////////////////////
// Math

float  Sqr(float a)        { return a * a; }
float  MaxComp(float3 a)   { return max(a.x, max(a.y, a.z)); }
bool   IsZero(float3 a)    { return a.x == 0.f && a.y == 0.f && a.z == 0.f; }
float  Luminance(float3 c) { return 0.212671f * c.x + 0.715160f * c.y + 0.072169f * c.z; }

float3 TransformPoint(float4 m[4], float3 p)
{
    const float4 r = m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3];
    return r.xyz / r.w;
}

struct Frame
{
    float3 mX, mY, mZ;

    [mutating] void SetFromZ(float3 z)
    {
        mZ = normalize(z);
        const float3 tmpX = (abs(mZ.x) > 0.99f) ? float3(0, 1, 0) : float3(1, 0, 0);
        mY = normalize(cross(mZ, tmpX));
        mX = cross(mY, mZ);
    }
    float3 ToWorld(float3 a) { return mX * a.x + mY * a.y + mZ * a.z; }
    float3 ToLocal(float3 a) { return float3(dot(a, mX), dot(a, mY), dot(a, mZ)); }
};

//////////////////////////////////////////////////////////////////////////
// Random numbers: TEA with 6 rounds as in the original (LEGACY_RNG), one generator per thread

struct Rng
{
    uint s0, s1;

    [mutating] uint GetUint()
    {
        uint sum = 0;
        const uint delta = 0x9e3779b9U;
        for(int i = 0; i < 6; i++)
        {
            sum += delta;
            s0 += ((s1 << 4) + 0xa341316cU) ^ (s1 + sum) ^ ((s1 >> 5) + 0xc8013ea4U);
            s1 += ((s0 << 4) + 0xad90777dU) ^ (s0 + sum) ^ ((s0 >> 5) + 0x7e95761eU);
        }
        return s0;
    }
    [mutating] float  GetFloat() { return (float(GetUint()) + 1.f) * (1.0f / 4294967297.0f); }
    [mutating] float2 GetVec2f() { const float a = GetFloat(); const float b = GetFloat(); return float2(a, b); }
    [mutating] float3 GetVec3f() { const float a = GetFloat(); const float b = GetFloat(); const float c = GetFloat(); return float3(a, b, c); }
};

// independent sequences for every pixel / light path, iteration and pass
Rng MakeRng(uint aIndex, uint aPass, uint aIterOffset = 0)
{
    Rng rng;
    rng.s0 = aIndex;
    rng.s1 = ((pc.iteration + aIterOffset) * 4u + aPass) ^ (pc.seed * 0x9e3779b9U);
    return rng;
}

//////////////////////////////////////////////////////////////////////////
// Camera

struct Ray   { float3 org; float3 dir; float tmin; };
struct Isect { float dist; int matID; int lightID; float3 normal; };

float3 RasterToWorld(float2 aRaster) { return TransformPoint(gGlobals[0].rasterToWorld, float3(aRaster, 0)); }
float2 WorldToRaster(float3 aWorld)  { return TransformPoint(gGlobals[0].worldToRaster, aWorld).xy; }

bool CheckRaster(float2 aPos)
{
    const float2 res = gGlobals[0].resolution;
    return aPos.x >= 0 && aPos.y >= 0 && aPos.x < res.x && aPos.y < res.y;
}

Ray GenerateRay(float2 aRaster)
{
    Ray res;
    res.org  = gGlobals[0].camPosition;
    res.dir  = normalize(RasterToWorld(aRaster) - res.org);
    res.tmin = 0;
    return res;
}

// Adds the normal at the first hit of a camera path, turned to the camera (one camera path per pixel)
void AddAovNormal(uint aPixel, float3 aRayDir, float3 aNormal)
{
    const float3 n = dot(aNormal, aRayDir) > 0.f ? -aNormal : aNormal;
    InterlockedAdd(gAovNormal[3 * aPixel + 0], n.x); // atomic: with persistent threads a subgroup shares a pixel
    InterlockedAdd(gAovNormal[3 * aPixel + 1], n.y);
    InterlockedAdd(gAovNormal[3 * aPixel + 2], n.z);
}

void AddColor(float2 aSample, float3 aColor) // atomic, light tracing writes to any pixel
{
    if(!CheckRaster(aSample))
        return;
    const uint i = 3 * (uint(aSample.x) + uint(aSample.y) * uint(gGlobals[0].resolution.x));
    InterlockedAdd(gColor[i + 0], aColor.x);
    InterlockedAdd(gColor[i + 1], aColor.y);
    InterlockedAdd(gColor[i + 2], aColor.z);
}

//////////////////////////////////////////////////////////////////////////
// Ray casting: triangles in the acceleration structure (traversal.slang), spheres analytically

bool IntersectSphere(Sphere aSphere, Ray aRay, inout Isect oResult)
{
    // floats instead of the doubles of the original, ray origins are offset by EPS_RAY
    const float3 transformedOrigin = aRay.org - aSphere.center;
    const float A = dot(aRay.dir, aRay.dir);
    const float B = 2 * dot(aRay.dir, transformedOrigin);
    const float C = dot(transformedOrigin, transformedOrigin) - aSphere.radius * aSphere.radius;
    const float disc = B * B - 4 * A * C;
    if(disc < 0)
        return false;
    const float discSqrt = sqrt(disc);
    const float q = (B < 0) ? ((-B - discSqrt) / 2.f) : ((-B + discSqrt) / 2.f);
    float t0 = q / A;
    float t1 = C / q;
    if(t0 > t1) { const float t = t0; t0 = t1; t1 = t; }
    float resT;
    if(t0 > aRay.tmin && t0 < oResult.dist)
        resT = t0;
    else if(t1 > aRay.tmin && t1 < oResult.dist)
        resT = t1;
    else
        return false;
    oResult.dist   = resT;
    oResult.matID  = aSphere.matID;
    oResult.normal = normalize(transformedOrigin + resT * aRay.dir);
    return true;
}

#include "traversal.slang"

bool Intersect(Ray aRay, inout Isect oResult)
{
    bool hit = IntersectTriangles(aRay, oResult);
    for(int i = 0; i < gGlobals[0].sphereCount; i++)
        hit = IntersectSphere(gSpheres[i], aRay, oResult) || hit;
    if(hit)
    {
        const Material mat = gMaterials[oResult.matID];
        oResult.lightID = mat.lightID;
        // opaque surfaces are two-sided (meshes of external scenes are not oriented); glass and lights are one-sided
        if(oResult.lightID < 0 && mat.ior < 0.f && dot(oResult.normal, aRay.dir) > 0.f)
            oResult.normal = -oResult.normal;
    }
    return hit;
}

bool Occluded(float3 aPoint, float3 aDir, float aTMax)
{
    Ray ray;
    ray.org  = aPoint + aDir * EPS_RAY;
    ray.dir  = aDir;
    ray.tmin = 0;
    Isect isect;
    isect.dist = aTMax - 2 * EPS_RAY;
    for(int i = 0; i < gGlobals[0].sphereCount; i++)
        if(IntersectSphere(gSpheres[i], ray, isect))
            return true;
    return OccludedTriangles(ray, isect.dist);
}
