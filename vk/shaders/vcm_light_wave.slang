// Light sub-paths of VertexCM, wavefront: every step of the paths is a separate kernel over all light paths,
// the state of paths is kept in buffers between the kernels, a finished path is marked with a flag
#include "vcm_light_common.slang"

[[vk::binding(15, 0)]] RWStructuredBuffer<LightPathState> gLightPaths;
[[vk::binding(16, 0)]] RWStructuredBuffer<Ray>            gLightRays;
[[vk::binding(17, 0)]] RWStructuredBuffer<Isect>          gLightIsects;
[[vk::binding(18, 0)]] RWStructuredBuffer<uint>           gLightDead;

[shader("compute")]
[numthreads(256, 1, 1)]
void light_generate(uint3 tid : SV_DispatchThreadID)
{
    if(tid.x >= pc.count)
        return;
    gLightPaths[tid.x] = StartLightPath(tid.x);
    gLightDead[tid.x]  = 0;
}

[shader("compute")]
[numthreads(256, 1, 1)]
void light_trace(uint3 tid : SV_DispatchThreadID)
{
    if(tid.x >= pc.count || gLightDead[tid.x] != 0)
        return;
    const Ray ray = SubPathRay(gLightPaths[tid.x].state);
    Isect isect;
    isect.dist = INF_DIST;
    if(!Intersect(ray, isect))
    {
        gLightDead[tid.x] = 1;
        return;
    }
    gLightRays[tid.x]   = ray;
    gLightIsects[tid.x] = isect;
}

[shader("compute")]
[numthreads(256, 1, 1)]
void light_hit(uint3 tid : SV_DispatchThreadID)
{
    if(tid.x >= pc.count || gLightDead[tid.x] != 0)
        return;
    LightPathState p = gLightPaths[tid.x];
    if(!LightHit(tid.x, gLightRays[tid.x], gLightIsects[tid.x], p))
        gLightDead[tid.x] = 1;
    gLightPaths[tid.x] = p;
}
