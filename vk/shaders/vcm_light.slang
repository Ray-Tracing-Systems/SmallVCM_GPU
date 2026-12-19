// Light sub-paths of VertexCM: one thread per light path, stores light vertices
#include "vertexcm.slang"

// Samples light emission
SubPathState GenerateLightSample(inout Rng aRng)
{
    // We sample lights uniformly
    const int   lightCount    = gGlobals[0].lightCount;
    const float lightPickProb = 1.f / lightCount;
    const int   lightID       = int(aRng.GetFloat() * lightCount);
    const float2 rndDirSamples = aRng.GetVec2f();
    const float2 rndPosSamples = aRng.GetVec2f();
    const Light light = GetLight(lightID);

    SubPathState state;
    float emissionPdfW, directPdfA, cosLight;
    state.mThroughput = Emit(light, rndDirSamples, rndPosSamples, state.mOrigin, state.mDirection, emissionPdfW, directPdfA, cosLight);
    emissionPdfW *= lightPickProb;
    directPdfA   *= lightPickProb;
    state.mThroughput   /= emissionPdfW;
    state.mPathLength    = 1;
    state.mIsFiniteLight = IsFinite(light) ? 1 : 0;
    state.mSpecularPath  = 0;

    // Light sub-path MIS quantities [tech. rep. (31)-(33)] partially, delta lights [tech. rep. (48)-(50)]
    state.dVCM = Mis(directPdfA / emissionPdfW);
    if(!IsDelta(light))
    {
        const float usedCosLight = IsFinite(light) ? cosLight : 1.f;
        state.dVC = Mis(usedCosLight / emissionPdfW);
    }
    else
        state.dVC = 0.f;
    state.dVM = state.dVC * pc.misVcWeightFactor;
    return state;
}

[shader("compute")]
[numthreads(256, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    const uint pathIdx = tid.x;
    if(pathIdx >= pc.count)
        return;
    const Globals g = gGlobals[0];
    Rng rng = MakeRng(pathIdx, 1);
    SubPathState lightState = GenerateLightSample(rng);
    const uint firstSlot = pathIdx * pc.maxLightVertices;
    uint stored = 0;

    for(;; ++lightState.mPathLength)
    {
        // Offset ray origin instead of setting tmin due to numeric issues in ray-sphere intersection
        Ray ray;
        ray.org  = lightState.mOrigin + lightState.mDirection * EPS_RAY;
        ray.dir  = lightState.mDirection;
        ray.tmin = 0;
        Isect isect;
        isect.dist = INF_DIST;
        if(!Intersect(ray, isect))
            break;
        const float3 hitPoint = ray.org + ray.dir * isect.dist;
        isect.dist += EPS_RAY;
        BSDF bsdf = MakeBSDF(ray, isect, true);
        if(!bsdf.IsValid())
            break;

        // Update the MIS quantities before storing them at the vertex [tech. rep. (31)-(33)] or [tech. rep. (34)-(36)].
        // Infinite lights use MIS handled via solid angle integration, so do not divide by the distance for such lights
        if(lightState.mPathLength > 1 || lightState.mIsFiniteLight == 1)
            lightState.dVCM *= Mis(Sqr(isect.dist));
        lightState.dVCM /= Mis(abs(bsdf.CosThetaFix()));
        lightState.dVC  /= Mis(abs(bsdf.CosThetaFix()));
        lightState.dVM  /= Mis(abs(bsdf.CosThetaFix()));

        // Store vertex, unless BSDF is purely specular, which prevents vertex connections and merging
        if(!bsdf.IsDelta() && (UseVC() || UseVM()) && stored < pc.maxLightVertices)
        {
            LightVertex lightVertex;
            lightVertex.mHitpoint   = hitPoint;
            lightVertex.mThroughput = lightState.mThroughput;
            lightVertex.mPathLength = lightState.mPathLength;
            lightVertex.mBsdf       = bsdf;
            lightVertex.dVCM = lightState.dVCM;
            lightVertex.dVC  = lightState.dVC;
            lightVertex.dVM  = lightState.dVM;
            gLightVertices [firstSlot + stored] = lightVertex;
            gLightVertexPos[firstSlot + stored] = float4(hitPoint, 1.f);
            stored++;
        }

        // Terminate if the path would become too long after scattering
        if(lightState.mPathLength + 2 > g.maxPathLength)
            break;
        // Continue random walk
        if(!SampleScattering(bsdf, hitPoint, lightState, rng))
            break;
    }
    gPathEnds[pathIdx] = stored;
}
