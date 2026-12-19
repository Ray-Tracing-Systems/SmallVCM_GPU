// Camera sub-paths of VertexCM: one thread per pixel, merging with light vertices of the hash grid
#include "vertexcm.slang"

// Generates new camera sample given a pixel index
SubPathState GenerateCameraSample(uint aPixelIndex, inout Rng aRng, out float2 oSample)
{
    const Globals g = gGlobals[0];
    const uint resX = uint(g.resolution.x);
    oSample = float2(aPixelIndex % resX, aPixelIndex / resX) + aRng.GetVec2f();
    const Ray primaryRay = GenerateRay(oSample);

    // Compute pdf conversion factor from area on image plane to solid angle on ray
    const float cosAtCamera = dot(g.camForward, primaryRay.dir);
    const float imagePointToCameraDist  = g.imagePlaneDist / cosAtCamera;
    const float imageToSolidAngleFactor = Sqr(imagePointToCameraDist) / cosAtCamera;
    const float cameraPdfW = imageToSolidAngleFactor;

    SubPathState state;
    state.mOrigin        = primaryRay.org;
    state.mDirection     = primaryRay.dir;
    state.mThroughput    = float3(1);
    state.mPathLength    = 1;
    state.mSpecularPath  = 1;
    state.mIsFiniteLight = 0;
    // Eye sub-path MIS quantities [tech. rep. (31)-(33)] partially
    state.dVCM = Mis(pc.lightSubPathCount / cameraPdfW);
    state.dVC  = 0;
    state.dVM  = 0;
    return state;
}

// Radiance of a light source hit by a camera ray multiplied by MIS weight (for Background: before updating the MIS quantities)
float3 GetLightRadiance(Light aLight, SubPathState aCameraState, float3 aHitpoint, float3 aRayDirection)
{
    const float lightPickProb = 1.f / gGlobals[0].lightCount;
    float directPdfA, emissionPdfW;
    const float3 radiance = GetRadiance(aLight, aRayDirection, aHitpoint, directPdfA, emissionPdfW);
    if(IsZero(radiance))
        return float3(0);
    // If we see light source directly from camera, no weighting is required
    if(aCameraState.mPathLength == 1)
        return radiance;
    // When using only vertex merging, we want purely specular paths to give radiance (cannot get it otherwise)
    if(UseVM() && !UseVC())
        return aCameraState.mSpecularPath != 0 ? radiance : float3(0);
    directPdfA   *= lightPickProb;
    emissionPdfW *= lightPickProb;
    // Partial eye sub-path MIS weight [tech. rep. (43)]
    const float wCamera = Mis(directPdfA) * aCameraState.dVCM + Mis(emissionPdfW) * aCameraState.dVC;
    // Full path MIS weight [tech. rep. (37)]
    return radiance / (1.f + wCamera);
}

// Merges a light vertex within the radius (RangeQuery::Process); BSDF of the camera vertex is used
float3 MergeVertex(LightVertex aLightVertex, BSDF aCameraBsdf, SubPathState aCameraState)
{
    const Globals g = gGlobals[0];
    // Reject if full path length below/above min/max path length
    if((aLightVertex.mPathLength + aCameraState.mPathLength > g.maxPathLength) ||
       (aLightVertex.mPathLength + aCameraState.mPathLength < g.minPathLength))
        return float3(0);
    // Retrieve light incoming direction in world coordinates
    const float3 lightDirection = aLightVertex.mBsdf.WorldDirFix();
    float cosCamera, cameraBsdfDirPdfW, cameraBsdfRevPdfW;
    const float3 cameraBsdfFactor = aCameraBsdf.Evaluate(lightDirection, cosCamera, cameraBsdfDirPdfW, cameraBsdfRevPdfW);
    if(IsZero(cameraBsdfFactor))
        return float3(0);
    cameraBsdfDirPdfW *= aCameraBsdf.ContinuationProb();
    // the continuation probability must come from light BSDF
    cameraBsdfRevPdfW *= aLightVertex.mBsdf.ContinuationProb();
    // Partial light sub-path MIS weight [tech. rep. (38)]
    const float wLight = aLightVertex.dVCM * pc.misVcWeightFactor + aLightVertex.dVM * Mis(cameraBsdfDirPdfW);
    // Partial eye sub-path MIS weight [tech. rep. (39)]
    const float wCamera = aCameraState.dVCM * pc.misVcWeightFactor + aCameraState.dVM * Mis(cameraBsdfRevPdfW);
    // Full path MIS weight [tech. rep. (37)]. No MIS for PPM
    const float misWeight = Ppm() ? 1.f : 1.f / (wLight + 1.f + wCamera);
    return misWeight * cameraBsdfFactor * aLightVertex.mThroughput;
}

// Range query of the hash grid (HashGrid::Process)
float3 MergeWithLightVertices(float3 aQueryPos, BSDF aCameraBsdf, SubPathState aCameraState)
{
    const float3 bboxMin = GridBBoxMin();
    const float3 bboxMax = GridBBoxMax();
    const float3 distMin = aQueryPos - bboxMin;
    const float3 distMax = bboxMax - aQueryPos;
    // The original rejects queries outside the bbox of light vertices. On GPU a hit point on
    // the boundary wall can land a rounding error outside it, so the test is widened by the radius.
    const float radius = sqrt(pc.radiusSqr);
    if(any(distMin < -radius) || any(distMax < -radius))
        return float3(0);
    const float3 cellPt = InvCellSize() * distMin;
    const float3 coordF = floor(cellPt);
    const int px = int(coordF.x);
    const int py = int(coordF.y);
    const int pz = int(coordF.z);
    const float3 fractCoord = cellPt - coordF;
    const int pxo = px + (fractCoord.x < 0.5f ? -1 : +1);
    const int pyo = py + (fractCoord.y < 0.5f ? -1 : +1);
    const int pzo = pz + (fractCoord.z < 0.5f ? -1 : +1);

    float3 contrib = float3(0);
    for(int j = 0; j < 8; j++)
    {
        const int3 cell = int3((j & 4) != 0 ? pxo : px, (j & 2) != 0 ? pyo : py, (j & 1) != 0 ? pzo : pz);
        const int2 range = GetCellRange(GetCellIndex(cell));
        for(int i = range.x; i < range.y; i++)
        {
            const uint   slot = gIndices[i];
            const float3 d    = aQueryPos - gLightVertexPos[slot].xyz;
            if(dot(d, d) <= pc.radiusSqr)
                contrib += MergeVertex(gLightVertices[slot], aCameraBsdf, aCameraState);
        }
    }
    return contrib;
}

[shader("compute")]
[numthreads(256, 1, 1)]
void main(uint3 tid : SV_DispatchThreadID)
{
    const uint pathIdx = tid.x;
    if(pathIdx >= pc.count)
        return;
    const Globals g = gGlobals[0];
    Rng rng = MakeRng(pathIdx, 2);
    float2 screenSample;
    SubPathState cameraState = GenerateCameraSample(pathIdx, rng, screenSample);
    float3 color = float3(0);

    for(;; ++cameraState.mPathLength)
    {
        Ray ray;
        ray.org  = cameraState.mOrigin + cameraState.mDirection * EPS_RAY;
        ray.dir  = cameraState.mDirection;
        ray.tmin = 0;
        Isect isect;
        isect.dist = INF_DIST;

        // Get radiance from environment
        if(!Intersect(ray, isect))
        {
            if(g.backgroundLight >= 0 && cameraState.mPathLength >= g.minPathLength)
                color += cameraState.mThroughput * GetLightRadiance(gLights[g.backgroundLight], cameraState, float3(0), ray.dir);
            break;
        }

        const float3 hitPoint = ray.org + ray.dir * isect.dist;
        isect.dist += EPS_RAY;
        BSDF bsdf = MakeBSDF(ray, isect, false);
        if(!bsdf.IsValid())
            break;

        // Update the MIS quantities [tech. rep. (31)-(33)] or [tech. rep. (34)-(36)]
        cameraState.dVCM *= Mis(Sqr(isect.dist));
        cameraState.dVCM /= Mis(abs(bsdf.CosThetaFix()));
        cameraState.dVC  /= Mis(abs(bsdf.CosThetaFix()));
        cameraState.dVM  /= Mis(abs(bsdf.CosThetaFix()));

        // Light source has been hit; terminate afterwards, since our light sources do not have reflective properties
        if(isect.lightID >= 0)
        {
            if(cameraState.mPathLength >= g.minPathLength)
                color += cameraState.mThroughput * GetLightRadiance(GetLight(isect.lightID), cameraState, hitPoint, ray.dir);
            break;
        }

        // Terminate if eye sub-path is too long for connections or merging
        if(cameraState.mPathLength >= g.maxPathLength)
            break;

        // Vertex merging: Merge with light vertices
        if(!bsdf.IsDelta() && UseVM())
        {
            color += cameraState.mThroughput * pc.vmNormalization * MergeWithLightVertices(hitPoint, bsdf, cameraState);
            // PPM merges only at the first non-specular surface from camera
            if(Ppm())
                break;
        }

        if(!SampleScattering(bsdf, hitPoint, cameraState, rng))
            break;
    }

    // light tracing writes to other pixels in the previous kernel, here each thread writes only its own pixel
    gColor[3 * pathIdx + 0] += color.x;
    gColor[3 * pathIdx + 1] += color.y;
    gColor[3 * pathIdx + 2] += color.z;
}
