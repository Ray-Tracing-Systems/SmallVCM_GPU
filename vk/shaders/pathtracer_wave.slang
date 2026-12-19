// Path tracer of pathtracer.h, wavefront: every step of the path is a separate kernel over all pixels,
// the state of paths is kept in buffers between the kernels, a finished path is marked with a flag
#include "pathtracer_common.slang"

[[vk::binding(8, 0)]]  RWStructuredBuffer<PathState> gPaths;
[[vk::binding(9, 0)]]  RWStructuredBuffer<Isect>     gIsects;
[[vk::binding(10, 0)]] RWStructuredBuffer<uint>      gHits;
[[vk::binding(11, 0)]] RWStructuredBuffer<uint>      gDead;

[shader("compute")]
[numthreads(256, 1, 1)]
void pt_generate(uint3 tid : SV_DispatchThreadID)
{
    if(tid.x >= pc.count)
        return;
    gPaths[tid.x] = GeneratePath(tid.x, tid.x, 0);
    gDead[tid.x]  = 0;
}

[shader("compute")]
[numthreads(256, 1, 1)]
void pt_trace(uint3 tid : SV_DispatchThreadID)
{
    if(tid.x >= pc.count || gDead[tid.x] != 0)
        return;
    Isect isect;
    isect.dist = INF_DIST;
    gHits[tid.x]   = Intersect(gPaths[tid.x].ray, isect) ? 1 : 0;
    gIsects[tid.x] = isect;
}

[shader("compute")]
[numthreads(256, 1, 1)]
void pt_bounce(uint3 tid : SV_DispatchThreadID)
{
    if(tid.x >= pc.count || gDead[tid.x] != 0)
        return;
    PathState s = gPaths[tid.x];
    if(!NextBounce(gHits[tid.x] != 0, gIsects[tid.x], s))
        gDead[tid.x] = 1;
    gPaths[tid.x] = s;
}

[shader("compute")]
[numthreads(256, 1, 1)]
void pt_add_color(uint3 tid : SV_DispatchThreadID)
{
    if(tid.x >= pc.count)
        return;
    AddPathColor(tid.x, gPaths[tid.x].color);
}
