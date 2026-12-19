// Path tracer with persistent threads: the threads of a subgroup compute samples of one pixel, a thread loops over
// subgroup-size pixels, so a pass gives subgroup-size samples of every pixel (the scheme of kernel_slicer '-persistent 1')
#include "pathtracer_common.slang"

[shader("compute")]
[numthreads(256, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    const uint lanes = WaveGetLaneCount();
    for(uint iter = 0; iter < lanes; iter++)
    {
        const uint pixID = (tid.x + iter * pc.count) / lanes;
        PathState s = GeneratePath(pixID, tid.x, iter);
        while(true)
        {
            Isect isect;
            isect.dist = INF_DIST;
            const bool hit = Intersect(s.ray, isect);
            if(!NextBounce(hit, isect, s))
                break;
        }
        const float3 color = WaveActiveSum(s.color); // sum over the threads of the pixel
        if(WaveIsFirstLane())
            AddPathColor(pixID, color);
    }
}
