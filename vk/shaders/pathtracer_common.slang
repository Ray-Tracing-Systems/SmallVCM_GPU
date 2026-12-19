// Path tracer of pathtracer.h: state of a path and one step of it, shared by the megakernel and the wavefront kernels
#include "scene.slang"
#include "sampling.slang"
#include "bsdf.slang"
#include "lights.slang"

float Mis2(float aSamplePdf, float aOtherPdf) { return aSamplePdf / (aSamplePdf + aOtherPdf); } // balance heuristic

struct PathState // the size is PT_PATH_STATE_SIZE in vk_renderer.cpp
{
    Ray    ray;
    Rng    rng;
    float2 sample;
    float3 pathWeight;
    float3 color;
    uint   pathLength;
    float  lastPdfW;
    uint   lastSpecular;
};

PathState GeneratePath(uint aPixID, uint aPathIdx, uint aIterOffset) // aPathIdx: index of the random sequence
{
    const uint resX = uint(gGlobals[0].resolution.x);
    PathState s;
    s.rng          = MakeRng(aPathIdx, 0, aIterOffset);
    s.sample       = float2(aPixID % resX, aPixID / resX) + s.rng.GetVec2f();
    s.ray          = GenerateRay(s.sample);
    s.pathWeight   = float3(1.f);
    s.color        = float3(0.f);
    s.pathLength   = 1;
    s.lastSpecular = 1;
    s.lastPdfW     = 1;
    return s;
}

// One step of the path (the body of the path loop of the original code) after tracing s.ray; returns false for termination
bool NextBounce(bool aHit, Isect isect, inout PathState s)
{
    const Globals g = gGlobals[0];
    const int   lightCount    = g.lightCount;
    const float lightPickProb = 1.f / lightCount;

    if(!aHit)
    {
        if(s.pathLength < g.minPathLength || g.backgroundLight < 0)
            return false;
        // For background we cheat with the A/W suffixes, and GetRadiance actually returns W instead of A
        float directPdfW, unused;
        const float3 contrib = GetRadiance(gLights[g.backgroundLight], s.ray.dir, float3(0), directPdfW, unused);
        if(IsZero(contrib))
            return false;
        float misWeight = 1.f;
        if(s.pathLength > 1 && s.lastSpecular == 0)
            misWeight = Mis2(s.lastPdfW, directPdfW * lightPickProb);
        s.color += s.pathWeight * misWeight * contrib;
        return false;
    }

    if(s.pathLength == 1)
        AddAovNormal(uint(s.sample.x) + uint(s.sample.y) * uint(g.resolution.x), s.ray.dir, isect.normal);

    const float3 hitPoint = s.ray.org + s.ray.dir * isect.dist;
    isect.dist += EPS_RAY;
    BSDF bsdf = MakeBSDF(s.ray, isect, false);
    if(!bsdf.IsValid())
        return false;

    // directly hit some light, lights do not reflect
    if(isect.lightID >= 0)
    {
        if(s.pathLength < g.minPathLength)
            return false;
        float directPdfA, unused;
        const float3 contrib = GetRadiance(GetLight(isect.lightID), s.ray.dir, hitPoint, directPdfA, unused);
        if(IsZero(contrib))
            return false;
        float misWeight = 1.f;
        if(s.pathLength > 1 && s.lastSpecular == 0)
        {
            const float directPdfW = PdfAtoW(directPdfA, isect.dist, bsdf.CosThetaFix());
            misWeight = Mis2(s.lastPdfW, directPdfW * lightPickProb);
        }
        s.color += s.pathWeight * misWeight * contrib;
        return false;
    }

    if(s.pathLength >= g.maxPathLength)
        return false;
    if(bsdf.ContinuationProb() == 0)
        return false;

    // next event estimation
    if(!bsdf.IsDelta() && s.pathLength + 1 >= g.minPathLength)
    {
        const int   lightID = int(s.rng.GetFloat() * lightCount);
        const Light light   = GetLight(lightID);
        float3 directionToLight;
        float  distance, directPdfW, emissionPdfW, cosAtLight;
        const float3 radiance = Illuminate(light, hitPoint, s.rng.GetVec2f(), directionToLight, distance, directPdfW, emissionPdfW, cosAtLight);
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
                    s.color += s.pathWeight * contrib;
            }
        }
    }

    // continue random walk
    {
        const float3 rndTriplet = s.rng.GetVec3f();
        float pdf, cosThetaOut;
        uint  sampledEvent;
        const float3 factor = bsdf.Sample(rndTriplet, s.ray.dir, pdf, cosThetaOut, sampledEvent);
        if(IsZero(factor))
            return false;
        // Russian roulette
        const float contProb = bsdf.ContinuationProb();
        s.lastSpecular = (sampledEvent & kSpecular) != 0 ? 1 : 0;
        s.lastPdfW     = pdf * contProb;
        if(contProb < 1.f)
        {
            if(s.rng.GetFloat() > contProb)
                return false;
            pdf *= contProb;
        }
        s.pathWeight *= factor * (cosThetaOut / pdf);
        // We offset ray origin instead of setting tmin due to numeric issues in ray-sphere intersection
        s.ray.org  = hitPoint + EPS_RAY * s.ray.dir;
        s.ray.tmin = 0.f;
    }

    s.pathLength++;
    return true;
}

// each thread writes only its own pixel
void AddPathColor(uint aPixID, float3 aColor)
{
    gColor[3 * aPixID + 0] += aColor.x;
    gColor[3 * aPixID + 1] += aColor.y;
    gColor[3 * aPixID + 2] += aColor.z;
}
