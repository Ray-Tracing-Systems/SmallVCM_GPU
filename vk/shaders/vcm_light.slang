// Light sub-paths of VertexCM: one thread per light path, stores light vertices and connects them to camera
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

        // Connect to camera, unless BSDF is purely specular
        if(!bsdf.IsDelta() && (UseVC() || LightTraceOnly()))
        {
            if(lightState.mPathLength + 1 >= g.minPathLength)
                ConnectToCamera(lightState, hitPoint, bsdf);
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
