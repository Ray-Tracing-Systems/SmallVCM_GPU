// Path tracer of pathtracer.h: one thread per pixel, the whole path in one kernel (megakernel)
#include "pathtracer_common.slang"

[shader("compute")]
[numthreads(256, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    const uint pixID = tid.x;
    if(pixID >= pc.count)
        return;
    PathState s = GeneratePath(pixID, pixID, 0);
    while(true)
    {
        Isect isect;
        isect.dist = INF_DIST;
        const bool hit = Intersect(s.ray, isect);
        if(!NextBounce(hit, isect, s))
            break;
    }
    AddPathColor(pixID, s.color);
}
