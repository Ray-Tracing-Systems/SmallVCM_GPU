// Light sub-paths of VertexCM: state of a light path and one step of it, shared by the megakernel and the wavefront kernels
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

// Computes contribution of light sample to camera by splatting it onto the framebuffer (atomically, any pixel)
void ConnectToCamera(SubPathState aLightState, float3 aHitpoint, BSDF aBsdf)
{
    const Globals g = gGlobals[0];
    float3 directionToCamera = g.camPosition - aHitpoint;
    // Check point is in front of camera
    if(dot(g.camForward, -directionToCamera) <= 0.f)
        return;
    // Check it projects to the screen (and where)
    const float2 imagePos = WorldToRaster(aHitpoint);
    if(!CheckRaster(imagePos))
        return;
    // Compute distance and normalize direction to camera
    const float distEye2 = dot(directionToCamera, directionToCamera);
    const float distance = sqrt(distEye2);
    directionToCamera   /= distance;
    // Get the BSDF
    float cosToCamera, bsdfDirPdfW, bsdfRevPdfW;
    const float3 bsdfFactor = aBsdf.Evaluate(directionToCamera, cosToCamera, bsdfDirPdfW, bsdfRevPdfW);
    if(IsZero(bsdfFactor))
        return;
    bsdfRevPdfW *= aBsdf.ContinuationProb();
    // Compute pdf conversion factor from image plane area to surface area
    const float cosAtCamera = dot(g.camForward, -directionToCamera);
    const float imagePointToCameraDist  = g.imagePlaneDist / cosAtCamera;
    const float imageToSolidAngleFactor = Sqr(imagePointToCameraDist) / cosAtCamera;
    const float imageToSurfaceFactor    = imageToSolidAngleFactor * abs(cosToCamera) / Sqr(distance);
    // The area pdf of aHitpoint as sampled from the camera (the pixel area is one)
    const float cameraPdfA = imageToSurfaceFactor;
    // Partial light sub-path weight [tech. rep. (46)]; partial eye sub-path weight is 0 [tech. rep. (47)]
    const float wLight = Mis(cameraPdfA / pc.lightSubPathCount) * (
        pc.misVmWeightFactor + aLightState.dVCM + aLightState.dVC * Mis(bsdfRevPdfW));
    // Full path MIS weight [tech. rep. (37)]. No MIS for traditional light tracing
    const float misWeight = LightTraceOnly() ? 1.f : (1.f / (wLight + 1.f));
    const float surfaceToImageFactor = 1.f / imageToSurfaceFactor;
    // Divide by surfaceToImageFactor to convert the pdf to image plane area, and by the number of light sub-paths
    const float3 contrib = misWeight * aLightState.mThroughput * bsdfFactor / (pc.lightSubPathCount * surfaceToImageFactor);
    if(!IsZero(contrib) && !Occluded(aHitpoint, directionToCamera, distance))
        AddColor(imagePos, contrib);
}

struct LightPathState // the size is LIGHT_PATH_STATE_SIZE in vk_renderer.cpp
{
    SubPathState state;
    Rng          rng;
    uint         stored; // number of stored light vertices
};

LightPathState StartLightPath(uint aPathIdx)
{
    LightPathState p;
    p.rng    = MakeRng(aPathIdx, 1);
    p.state  = GenerateLightSample(p.rng);
    p.stored = 0;
    gPathEnds[aPathIdx] = 0;
    return p;
}

// Offset ray origin instead of setting tmin due to numeric issues in ray-sphere intersection
Ray LightRay(SubPathState aState)
{
    Ray ray;
    ray.org  = aState.mOrigin + aState.mDirection * EPS_RAY;
    ray.dir  = aState.mDirection;
    ray.tmin = 0;
    return ray;
}

// Processes a hit point of a light path (the body of the light path loop of the original code); returns false for termination
bool LightHit(uint aPathIdx, Ray ray, Isect isect, inout LightPathState p)
{
    const Globals g = gGlobals[0];
    const float3 hitPoint = ray.org + ray.dir * isect.dist;
    isect.dist += EPS_RAY;
    BSDF bsdf = MakeBSDF(ray, isect, true);
    if(!bsdf.IsValid())
        return false;

    // Update the MIS quantities before storing them at the vertex [tech. rep. (31)-(33)] or [tech. rep. (34)-(36)].
    // Infinite lights use MIS handled via solid angle integration, so do not divide by the distance for such lights
    if(p.state.mPathLength > 1 || p.state.mIsFiniteLight == 1)
        p.state.dVCM *= Mis(Sqr(isect.dist));
    p.state.dVCM /= Mis(abs(bsdf.CosThetaFix()));
    p.state.dVC  /= Mis(abs(bsdf.CosThetaFix()));
    p.state.dVM  /= Mis(abs(bsdf.CosThetaFix()));

    // Store vertex, unless BSDF is purely specular, which prevents vertex connections and merging
    if(!bsdf.IsDelta() && (UseVC() || UseVM()) && p.stored < pc.maxLightVertices)
    {
        LightVertex lightVertex;
        lightVertex.mHitpoint   = hitPoint;
        lightVertex.mThroughput = p.state.mThroughput;
        lightVertex.mPathLength = p.state.mPathLength;
        lightVertex.mBsdf       = bsdf;
        lightVertex.dVCM = p.state.dVCM;
        lightVertex.dVC  = p.state.dVC;
        lightVertex.dVM  = p.state.dVM;
        const uint slot = aPathIdx * pc.maxLightVertices + p.stored;
        gLightVertices [slot] = lightVertex;
        gLightVertexPos[slot] = float4(hitPoint, 1.f);
        p.stored++;
        gPathEnds[aPathIdx] = p.stored;
    }

    // Connect to camera, unless BSDF is purely specular
    if(!bsdf.IsDelta() && (UseVC() || LightTraceOnly()))
    {
        if(p.state.mPathLength + 1 >= g.minPathLength)
            ConnectToCamera(p.state, hitPoint, bsdf);
    }

    // Terminate if the path would become too long after scattering
    if(p.state.mPathLength + 2 > g.maxPathLength)
        return false;
    // Continue random walk
    if(!SampleScattering(bsdf, hitPoint, p.state, p.rng))
        return false;
    p.state.mPathLength++;
    return true;
}
