// Path tracer of pathtracer.h: one thread per pixel, the whole path in one kernel (megakernel)
#include "scene.slang"
#include "sampling.slang"
#include "bsdf.slang"
#include "lights.slang"

float Mis2(float aSamplePdf, float aOtherPdf) { return aSamplePdf / (aSamplePdf + aOtherPdf); } // balance heuristic

[shader("compute")]
[numthreads(256, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    const Globals g = gGlobals[0];
    const uint resX = uint(g.resolution.x);
    const uint pixID = tid.x;
    if(pixID >= resX * uint(g.resolution.y))
        return;

    Rng rng = MakeRng(pixID, 0);
    const int   lightCount    = g.lightCount;
    const float lightPickProb = 1.f / lightCount;

    const float2 sample = float2(pixID % resX, pixID / resX) + rng.GetVec2f();
    Ray   ray = GenerateRay(sample);
    Isect isect;
    isect.dist = INF_DIST;

    float3 pathWeight   = float3(1.f);
    float3 color        = float3(0.f);
    uint   pathLength   = 1;
    bool   lastSpecular = true;
    float  lastPdfW     = 1;

    for(;; ++pathLength)
    {
        if(!Intersect(ray, isect))
        {
            if(pathLength < g.minPathLength || g.backgroundLight < 0)
                break;
            // For background we cheat with the A/W suffixes, and GetRadiance actually returns W instead of A
            float directPdfW, unused;
            const float3 contrib = GetRadiance(gLights[g.backgroundLight], ray.dir, float3(0), directPdfW, unused);
            if(IsZero(contrib))
                break;
            float misWeight = 1.f;
            if(pathLength > 1 && !lastSpecular)
                misWeight = Mis2(lastPdfW, directPdfW * lightPickProb);
            color += pathWeight * misWeight * contrib;
            break;
        }

        const float3 hitPoint = ray.org + ray.dir * isect.dist;
        isect.dist += EPS_RAY;
        BSDF bsdf = MakeBSDF(ray, isect, false);
        if(!bsdf.IsValid())
            break;

        // directly hit some light, lights do not reflect
        if(isect.lightID >= 0)
        {
            if(pathLength < g.minPathLength)
                break;
            float directPdfA, unused;
            const float3 contrib = GetRadiance(GetLight(isect.lightID), ray.dir, hitPoint, directPdfA, unused);
            if(IsZero(contrib))
                break;
            float misWeight = 1.f;
            if(pathLength > 1 && !lastSpecular)
            {
                const float directPdfW = PdfAtoW(directPdfA, isect.dist, bsdf.CosThetaFix());
                misWeight = Mis2(lastPdfW, directPdfW * lightPickProb);
            }
            color += pathWeight * misWeight * contrib;
            break;
        }

        if(pathLength >= g.maxPathLength)
            break;
        if(bsdf.ContinuationProb() == 0)
            break;

        // next event estimation
        if(!bsdf.IsDelta() && pathLength + 1 >= g.minPathLength)
        {
            const int   lightID = int(rng.GetFloat() * lightCount);
            const Light light   = GetLight(lightID);
            float3 directionToLight;
            float  distance, directPdfW, emissionPdfW, cosAtLight;
            const float3 radiance = Illuminate(light, hitPoint, rng.GetVec2f(), directionToLight, distance, directPdfW, emissionPdfW, cosAtLight);
            if(!IsZero(radiance))
            {
                float bsdfPdfW, bsdfRevPdfW, cosThetaOut;
                const float3 factor = bsdf.Evaluate(directionToLight, cosThetaOut, bsdfPdfW, bsdfRevPdfW);
                if(!IsZero(factor))
                {
                    float weight = 1.f;
                    if(!IsDelta(light))
                    {
                        bsdfPdfW *= bsdf.ContinuationProb();
                        weight = Mis2(directPdfW * lightPickProb, bsdfPdfW);
                    }
                    const float3 contrib = (weight * cosThetaOut / (lightPickProb * directPdfW)) * (radiance * factor);
                    if(!Occluded(hitPoint, directionToLight, distance))
                        color += pathWeight * contrib;
                }
            }
        }

        // continue random walk
        {
            const float3 rndTriplet = rng.GetVec3f();
            float pdf, cosThetaOut;
            uint  sampledEvent;
            const float3 factor = bsdf.Sample(rndTriplet, ray.dir, pdf, cosThetaOut, sampledEvent);
            if(IsZero(factor))
                break;
            // Russian roulette
            const float contProb = bsdf.ContinuationProb();
            lastSpecular = (sampledEvent & kSpecular) != 0;
            lastPdfW     = pdf * contProb;
            if(contProb < 1.f)
            {
                if(rng.GetFloat() > contProb)
                    break;
                pdf *= contProb;
            }
            pathWeight *= factor * (cosThetaOut / pdf);
            // We offset ray origin instead of setting tmin due to numeric issues in ray-sphere intersection
            ray.org    = hitPoint + EPS_RAY * ray.dir;
            ray.tmin   = 0.f;
            isect.dist = INF_DIST;
        }
    }

    // each thread writes only its own pixel
    gColor[3 * pixID + 0] += color.x;
    gColor[3 * pixID + 1] += color.y;
    gColor[3 * pixID + 2] += color.z;
}
