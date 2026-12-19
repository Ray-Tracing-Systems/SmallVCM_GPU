// Camera sub-paths of VertexCM, wavefront: every step of the paths is a separate kernel over all pixels,
// the state of paths is kept in buffers between the kernels, a finished path is marked with a flag
#include "vcm_camera_common.slang"

[[vk::binding(19, 0)]] RWStructuredBuffer<CameraPathState> gCameraPaths;
[[vk::binding(20, 0)]] RWStructuredBuffer<Ray>             gCameraRays;
[[vk::binding(21, 0)]] RWStructuredBuffer<Isect>           gCameraIsects;
[[vk::binding(22, 0)]] RWStructuredBuffer<uint>            gCameraDead;

[shader("compute")]
[numthreads(256, 1, 1)]
void camera_generate(uint3 tid : SV_DispatchThreadID)
{
    if(tid.x >= pc.count)
        return;
    gCameraPaths[tid.x] = StartCameraPath(tid.x);
    gCameraDead[tid.x]  = 0;
}

// traces the ray of a camera path, adds radiance from environment if it is missed
[shader("compute")]
[numthreads(256, 1, 1)]
void camera_trace(uint3 tid : SV_DispatchThreadID)
{
    if(tid.x >= pc.count || gCameraDead[tid.x] != 0)
        return;
    const Ray ray = SubPathRay(gCameraPaths[tid.x].state);
    Isect isect;
    isect.dist = INF_DIST;
    if(!Intersect(ray, isect))
    {
        CameraPathState p = gCameraPaths[tid.x];
        CameraMiss(ray, p);
        gCameraPaths[tid.x] = p;
        gCameraDead[tid.x]  = 1;
        return;
    }
    gCameraRays[tid.x]   = ray;
    gCameraIsects[tid.x] = isect;
}

[shader("compute")]
[numthreads(256, 1, 1)]
void camera_hit(uint3 tid : SV_DispatchThreadID)
{
    if(tid.x >= pc.count || gCameraDead[tid.x] != 0)
        return;
    CameraPathState p = gCameraPaths[tid.x];
    if(!CameraHit(tid.x, gCameraRays[tid.x], gCameraIsects[tid.x], p))
        gCameraDead[tid.x] = 1;
    gCameraPaths[tid.x] = p;
}

[shader("compute")]
[numthreads(256, 1, 1)]
void camera_add_color(uint3 tid : SV_DispatchThreadID)
{
    if(tid.x >= pc.count)
        return;
    AddCameraColor(tid.x, gCameraPaths[tid.x].color);
}
