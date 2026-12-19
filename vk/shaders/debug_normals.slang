// M1: checks the scene buffers, the camera and ray casting: color = |normal| of the first hit
#include "scene.slang"

[shader("compute")]
[numthreads(256, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    const uint resX = uint(gGlobals[0].resolution.x);
    if(tid.x >= resX * uint(gGlobals[0].resolution.y))
        return;
    const float2 sample = float2(tid.x % resX, tid.x / resX) + 0.5f;
    Isect isect;
    isect.dist = INF_DIST;
    float3 color = float3(0);
    if(Intersect(GenerateRay(sample), isect))
        color = abs(isect.normal) * (isect.lightID >= 0 ? 2.f : 1.f);
    gColor[3 * tid.x + 0] += color.x;
    gColor[3 * tid.x + 1] += color.y;
    gColor[3 * tid.x + 2] += color.z;
}
