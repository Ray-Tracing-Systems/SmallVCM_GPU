// Common part of the kernels of VertexCM (vertexcm.h): sub-path state, light vertices, MIS, scattering, hash grid
#include "scene.slang"
#include "sampling.slang"
#include "bsdf.slang"
#include "lights.slang"

static const uint ALG_LT  = 0; // the order of VertexCM::AlgorithmType
static const uint ALG_PPM = 1;
static const uint ALG_BPM = 2;
static const uint ALG_BPT = 3;
static const uint ALG_VCM = 4;

bool UseVM()          { return pc.algorithm == ALG_PPM || pc.algorithm == ALG_BPM || pc.algorithm == ALG_VCM; }
bool UseVC()          { return pc.algorithm == ALG_BPT || pc.algorithm == ALG_VCM; }
bool LightTraceOnly() { return pc.algorithm == ALG_LT; }
bool Ppm()            { return pc.algorithm == ALG_PPM; }

struct SubPathState
{
    float3 mOrigin;
    float3 mDirection;
    float3 mThroughput;
    uint   mPathLength;
    uint   mIsFiniteLight;
    uint   mSpecularPath;
    float  dVCM;
    float  dVC;
    float  dVM;
};

// the size is LIGHT_VERTEX_SIZE in vk_renderer.cpp
struct LightVertex
{
    float3 mHitpoint;
    float3 mThroughput;
    uint   mPathLength;
    BSDF   mBsdf;
    float  dVCM;
    float  dVC;
    float  dVM;
};

// Light vertices of a light path are in slots [path * maxLightVertices, path * maxLightVertices + gPathEnds[path])
[[vk::binding(8,  0)]] RWStructuredBuffer<LightVertex> gLightVertices;
[[vk::binding(9,  0)]] RWStructuredBuffer<float4>      gLightVertexPos;  // positions only, for the hash grid
[[vk::binding(10, 0)]] RWStructuredBuffer<uint>        gPathEnds;        // number of light vertices of each light path
[[vk::binding(11, 0)]] RWStructuredBuffer<int>         gCellEnds;
[[vk::binding(12, 0)]] RWStructuredBuffer<uint>        gIndices;         // slots of light vertices sorted by cells
[[vk::binding(13, 0)]] RWStructuredBuffer<uint>        gGridBBox;        // min xyz, max xyz as ordered uints
[[vk::binding(14, 0)]] RWStructuredBuffer<int>         gScanSums;        // sums of blocks of the prefix sum

float Mis(float aPdf) { return aPdf; } // balance heuristic

// Offset ray origin instead of setting tmin due to numeric issues in ray-sphere intersection
Ray SubPathRay(SubPathState aState)
{
    Ray ray;
    ray.org  = aState.mOrigin + aState.mDirection * EPS_RAY;
    ray.dir  = aState.mDirection;
    ray.tmin = 0;
    return ray;
}

// Samples a scattering direction of a camera or light sub-path, returns false for termination
bool SampleScattering(BSDF aBsdf, float3 aHitPoint, inout SubPathState aoState, inout Rng aRng)
{
    // x,y for direction, z for component. No rescaling happens
    const float3 rndTriplet = aRng.GetVec3f();
    float bsdfDirPdfW, cosThetaOut;
    uint  sampledEvent;
    const float3 bsdfFactor = aBsdf.Sample(rndTriplet, aoState.mDirection, bsdfDirPdfW, cosThetaOut, sampledEvent);
    if(IsZero(bsdfFactor))
        return false;

    // If we sampled specular event, then the reverse probability cannot be evaluated,
    // but we know it is exactly the same as forward probability, so just set it.
    float bsdfRevPdfW = bsdfDirPdfW;
    if((sampledEvent & kSpecular) == 0)
        bsdfRevPdfW = aBsdf.Pdf(aoState.mDirection, true);

    // Russian roulette
    const float contProb = aBsdf.ContinuationProb();
    if(aRng.GetFloat() > contProb)
        return false;
    bsdfDirPdfW *= contProb;
    bsdfRevPdfW *= contProb;

    // Sub-path MIS quantities for the next vertex, completed after tracing the ray
    if((sampledEvent & kSpecular) != 0)
    {
        // Specular scattering case [tech. rep. (53)-(55)]
        aoState.dVCM = 0.f;
        aoState.dVC *= Mis(cosThetaOut);
        aoState.dVM *= Mis(cosThetaOut);
        aoState.mSpecularPath &= 1;
    }
    else
    {
        // [tech. rep. (34)-(36)]
        aoState.dVC = Mis(cosThetaOut / bsdfDirPdfW) * (aoState.dVC * Mis(bsdfRevPdfW) + aoState.dVCM + pc.misVmWeightFactor);
        aoState.dVM = Mis(cosThetaOut / bsdfDirPdfW) * (aoState.dVM * Mis(bsdfRevPdfW) + aoState.dVCM * pc.misVcWeightFactor + 1.f);
        aoState.dVCM = Mis(1.f / bsdfDirPdfW);
        aoState.mSpecularPath &= 0;
    }
    aoState.mOrigin = aHitPoint;
    aoState.mThroughput *= bsdfFactor * (cosThetaOut / bsdfDirPdfW);
    return true;
}

//////////////////////////////////////////////////////////////////////////
// Hash grid (hashgrid.h): cells of the size 2 * radius in the bounding box of the light vertices

uint  OrderedUint(float a)   { const uint u = asuint(a); return (u & 0x80000000) != 0 ? ~u : (u | 0x80000000); }
float FromOrderedUint(uint u){ return asfloat((u & 0x80000000) != 0 ? (u & 0x7FFFFFFF) : ~u); }

float3 GridBBoxMin() { return float3(FromOrderedUint(gGridBBox[0]), FromOrderedUint(gGridBBox[1]), FromOrderedUint(gGridBBox[2])); }
float3 GridBBoxMax() { return float3(FromOrderedUint(gGridBBox[3]), FromOrderedUint(gGridBBox[4]), FromOrderedUint(gGridBBox[5])); }
float  InvCellSize() { return 1.f / (2.f * sqrt(pc.radiusSqr)); }

int GetCellIndex(int3 aCoord)
{
    const uint x = uint(aCoord.x);
    const uint y = uint(aCoord.y);
    const uint z = uint(aCoord.z);
    return int(((x * 73856093u) ^ (y * 19349663u) ^ (z * 83492791u)) % pc.cellCount);
}

int GetCellIndex(float3 aPoint, float3 aBBoxMin)
{
    return GetCellIndex(int3(floor(InvCellSize() * (aPoint - aBBoxMin))));
}

int2 GetCellRange(int aCellIndex)
{
    if(aCellIndex == 0)
        return int2(0, gCellEnds[0]);
    return int2(gCellEnds[aCellIndex - 1], gCellEnds[aCellIndex]);
}

bool IsLightVertexValid(uint aSlot) { return (aSlot % pc.maxLightVertices) < gPathEnds[aSlot / pc.maxLightVertices]; }
