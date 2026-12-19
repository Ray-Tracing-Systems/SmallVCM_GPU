// Camera sub-paths of VertexCM: one thread per pixel, connections to lights and light vertices, merging with light
// vertices of the hash grid (megakernel)
#include "vcm_camera_common.slang"

[shader("compute")]
[numthreads(256, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    const uint pathIdx = tid.x;
    if(pathIdx >= pc.count)
        return;
    CameraPathState p = StartCameraPath(pathIdx);
    while(true)
    {
        const Ray ray = SubPathRay(p.state);
        Isect isect;
        isect.dist = INF_DIST;
        if(!Intersect(ray, isect))
        {
            CameraMiss(ray, p);
            break;
        }
        if(!CameraHit(pathIdx, ray, isect, p))
            break;
    }
    AddCameraColor(pathIdx, p.color);
}
