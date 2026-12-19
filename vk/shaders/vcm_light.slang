// Light sub-paths of VertexCM: one thread per light path, stores light vertices and connects them to camera (megakernel)
#include "vcm_light_common.slang"

[shader("compute")]
[numthreads(256, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    const uint pathIdx = tid.x;
    if(pathIdx >= pc.count)
        return;
    LightPathState p = StartLightPath(pathIdx);
    while(true)
    {
        const Ray ray = SubPathRay(p.state);
        Isect isect;
        isect.dist = INF_DIST;
        if(!Intersect(ray, isect) || !LightHit(pathIdx, ray, isect, p))
            break;
    }
}
