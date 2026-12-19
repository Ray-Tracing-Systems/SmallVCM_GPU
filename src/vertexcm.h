/*
 * Copyright (C) 2012, Tomas Davidovic (http://www.davidovic.cz)
 *
 * Permission is hereby granted, free of charge, to any person obtaining
 * a copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom
 * the Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included
 * in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
 * IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
 * DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
 * TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE
 * OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 * (The above is MIT License: http://en.wikipedia.org/wiki/MIT_License)
 */

#ifndef __VERTEXCM_H__
#define __VERTEXCM_H__

#include <vector>
#include <cmath>
#include <cassert>
#include <cstdio>
#include <numeric>
#include "renderer.h"
#include "bsdf.h"
#include "rng.h"

////////////////////////////////////////////////////////////////////////////////
// A NOTE ON PATH MIS WEIGHT EVALUATION
////////////////////////////////////////////////////////////////////////////////
//
// We compute path MIS weights iteratively as we trace the light and eye
// sub-paths. We cache three floating points quantities at each sub-path vertex:
//
//   dVCM  dVC  dVM
//
// These quantities represent partial weights associated with the sub-path. When
// we connect or merge one vertex to another, we use these quantities to quickly
// evaluate the MIS weight for the full path we have constructed. This scheme is
// presented in the technical report
//
//   "Implementing Vertex Connection and Merging"
//   http://www.iliyan.com/publications/ImplementingVCM
//
// The MIS code in the VertexCM class references the corresponding equations in
// the report in the form
//
//   [tech. rep. (##)]
//
// where ## is the equation number. 
//

class VertexCM : public AbstractRenderer
{
public: // nested types are used by the generated class (kernel_slicer)
    // The sole point of this structure is to make carrying around the ray baggage easier.
    struct SubPathState
    {
        Vec3f mOrigin;             // Path origin
        Vec3f mDirection;          // Where to go next
        Vec3f mThroughput;         // Path throughput
        uint  mPathLength;         // Number of path segments, including this
        uint  mIsFiniteLight;      // Just generate by finite light
        uint  mSpecularPath;       // All scattering events so far were specular

        float dVCM; // MIS quantity used for vertex connection and merging
        float dVC;  // MIS quantity used for vertex connection
        float dVM;  // MIS quantity used for vertex merging
    };

    // Path vertex, used for merging and connection
    struct PathVertex
    {
        Vec3f mHitpoint;   // Position of the vertex
        Vec3f mThroughput; // Path throughput (including emission)
        uint  mPathLength; // Number of segments between source and vertex

        // Stores all required local information, including incoming direction.
        BSDF  mBsdf;

        float dVCM; // MIS quantity used for vertex connection and merging
        float dVC;  // MIS quantity used for vertex connection
        float dVM;  // MIS quantity used for vertex merging

        // Used by HashGrid
        const Vec3f& GetPosition() const
        {
            return mHitpoint;
        }
    };

    typedef PathVertex CameraVertex;
    typedef PathVertex LightVertex;

    typedef BSDF       CameraBSDF;
    typedef BSDF       LightBSDF;

    // Range query used for PPM, BPT, and VCM. When HashGrid finds a vertex
    // within range -- MergeVertex() is called and vertex
    // merging is performed. BSDF of the camera vertex is used.
    // (It was the method Process of class RangeQuery, which kept references to the renderer.)
    Vec3f MergeVertex(
        const LightVertex  &aLightVertex,
        const CameraBSDF   &aCameraBsdf,
        const SubPathState &aCameraState) const
    {
        // Reject if full path length below/above min/max path length
        if((aLightVertex.mPathLength + aCameraState.mPathLength > mMaxPathLength) ||
           (aLightVertex.mPathLength + aCameraState.mPathLength < mMinPathLength))
             return Vec3f(0.f);

        // Retrieve light incoming direction in world coordinates
        const Vec3f lightDirection = aLightVertex.mBsdf.WorldDirFix();

        float cosCamera, cameraBsdfDirPdfW, cameraBsdfRevPdfW;
        const Vec3f cameraBsdfFactor = aCameraBsdf.Evaluate(
            lightDirection, cosCamera, &cameraBsdfDirPdfW,
            &cameraBsdfRevPdfW);

        if(IsZero(cameraBsdfFactor))
            return Vec3f(0.f);

        cameraBsdfDirPdfW *= aCameraBsdf.ContinuationProb();

        // Even though this is pdf from camera BSDF, the continuation probability
        // must come from light BSDF, because that would govern it if light path
        // actually continued
        cameraBsdfRevPdfW *= aLightVertex.mBsdf.ContinuationProb();

        // Partial light sub-path MIS weight [tech. rep. (38)]
        const float wLight = aLightVertex.dVCM * mMisVcWeightFactor +
            aLightVertex.dVM * Mis(cameraBsdfDirPdfW);

        // Partial eye sub-path MIS weight [tech. rep. (39)]
        const float wCamera = aCameraState.dVCM * mMisVcWeightFactor +
            aCameraState.dVM * Mis(cameraBsdfRevPdfW);

        // Full path MIS weight [tech. rep. (37)]. No MIS for PPM
        const float misWeight = mPpm ?
            1.f :
            1.f / (wLight + 1.f + wCamera);

        return misWeight * cameraBsdfFactor * aLightVertex.mThroughput;
    }

public:

    enum AlgorithmType
    {
        // light vertices contribute to camera,
        // No MIS weights (dVCM, dVM, dVC all ignored)
        kLightTrace = 0,

        // Camera and light vertices merged on first non-specular surface from camera.
        // Cannot handle mixed specular + non-specular materials.
        // No MIS weights (dVCM, dVM, dVC all ignored)
        kPpm,

        // Camera and light vertices merged on along full path.
        // dVCM and dVM used for MIS
        kBpm,

        // Standard bidirectional path tracing
        // dVCM and dVC used for MIS
        kBpt,

        // Vertex connection and mering
        // dVCM, dVM, and dVC used for MIS
        kVcm
    };

public:

    VertexCM(
        const Scene&  aScene,
        AlgorithmType aAlgorithm,
        const float   aRadiusFactor,
        const float   aRadiusAlpha,
        int           aSeed = 1234
    ) :
        AbstractRenderer(aScene, aSeed),
        mUseVM(false),
        mUseVC(false),
        mLightTraceOnly(false),
        mPpm(false)
    {
        switch(aAlgorithm)
        {
        case kLightTrace:
            mLightTraceOnly = true;
            break;
        case kPpm:
            mPpm   = true;
            mUseVM = true;
            break;
        case kBpm:
            mUseVM = true;
            break;
        case kBpt:
            mUseVC = true;
            break;
        case kVcm:
            mUseVC = true;
            mUseVM = true;
            break;
        default:
            printf("Unknown algorithm requested\n");
            break;
        }

        if(mPpm)
        {
            // We will check the scene to make sure it does not contain mixed
            // specular and non-specular materials
            for(int i = 0; i < GetMaterialCount(); ++i)
            {
                const Material &mat = GetMaterial(i);

                const bool hasNonSpecular =
                    (MaxComp(mat.mDiffuseReflectance) > 0) ||
                    (MaxComp(mat.mPhongReflectance) > 0);

                const bool hasSpecular =
                    (MaxComp(mat.mMirrorReflectance) > 0) ||
                    (mat.mIOR > 0);

                if(hasNonSpecular && hasSpecular)
                {
                    printf(
                        "*WARNING* Our PPM implementation cannot handle materials mixing\n"
                        "Specular and NonSpecular BSDFs. The extension would be\n"
                        "fairly straightforward. In SampleScattering for camera sub-paths\n"
                        "limit the considered events to Specular only.\n"
                        "Merging will use non-specular components, scattering will be specular.\n"
                        "If there is no specular component, the ray will terminate.\n\n");

                    printf("We are now switching from *PPM* to *BPM*, which can handle the scene\n\n");

                    mPpm = false;
                    break;
                }
            }
        }

        mBaseRadius  = aRadiusFactor * mSceneSphere.mSceneRadius;
        mRadiusAlpha = aRadiusAlpha;
    }

    // Light vertices of each light path are stored in its own fixed range of slots (instead of
    // push_back into one vector), so light paths can be traced in parallel
#ifndef KERNEL_SLICER
    virtual void Prepare()
    {
        AbstractRenderer::Prepare();

        const int pathCount = int(mCamera.mResolution.x) * int(mCamera.mResolution.y);

        // A light path stores vertices with path length 1 .. mMaxPathLength-1
        mMaxLightVertices = std::max(1u, mMaxPathLength - 1);
        mLightVertexCount.resize(pathCount, 0);
        mLightVertices.resize((mUseVC || mUseVM) ? pathCount * mMaxLightVertices : 1);
        mLightVertexPos.resize(mUseVM ? pathCount * mMaxLightVertices : 1);

        // The number of cells is somewhat arbitrary, but seems to work ok
        mCellEnds.resize(mUseVM ? pathCount : 1);
        mIndices.resize(mUseVM ? pathCount * mMaxLightVertices : 1);
    }
#endif

    virtual void RunIteration(int aIteration)
    {
        // While we have the same number of pixels (camera paths)
        // and light paths, we do keep them separate for clarity reasons
        const int resX = int(mCamera.mResolution.x);
        const int resY = int(mCamera.mResolution.y);
        const int pathCount = resX * resY;
        mScreenPixelCount = float(resX * resY);
        mLightSubPathCount   = float(resX * resY);

        // Setup our radius, 1st iteration has aIteration == 0, thus offset
        float radius = mBaseRadius;
        radius /= std::pow(float(aIteration + 1), 0.5f * (1 - mRadiusAlpha));
        // Purely for numeric stability
        radius = std::max(radius, 1e-7f);
        const float radiusSqr = Sqr(radius);

        // Factor used to normalise vertex merging contribution.
        // We divide the summed up energy by disk radius and number of light paths
        mVmNormalization = 1.f / (radiusSqr * PI_F * mLightSubPathCount);

        // MIS weight constant [tech. rep. (20)], with n_VC = 1 and n_VM = mLightPathCount
        const float etaVCM = (PI_F * radiusSqr) * mLightSubPathCount;
        mMisVmWeightFactor = mUseVM ? Mis(etaVCM)       : 0.f;
        mMisVcWeightFactor = mUseVC ? Mis(1.f / etaVCM) : 0.f;

        // Grid for merging
        mRadius      = radius;
        mRadiusSqr   = radiusSqr;
        mCellSize    = mRadius * 2.f;
        mInvCellSize = 1.f / mCellSize;

        // Members which are changed every iteration are copied to GPU
        UpdateMembersPlainData();

        //////////////////////////////////////////////////////////////////////////
        // Generate light paths
        //////////////////////////////////////////////////////////////////////////
        TraceLightPathBlock(uint(pathCount), uint(aIteration), mMaxPathLength, 1);

        //////////////////////////////////////////////////////////////////////////
        // Build hash grid
        //////////////////////////////////////////////////////////////////////////

        // Only build grid when merging (VCM, BPM, and PPM)
        if(mUseVM)
            BuildHashGrid(uint(pathCount * mMaxLightVertices), uint(mCellEnds.size()));

        //////////////////////////////////////////////////////////////////////////
        // Generate camera paths
        //////////////////////////////////////////////////////////////////////////

        // Unless rendering with traditional light tracing
        if(!mLightTraceOnly)
            TraceCameraPathBlock(uint(pathCount), uint(aIteration), mMaxPathLength, 1);

        mIterations++;
    }

    //////////////////////////////////////////////////////////////////////////
    // Light paths: control function and kernels. On GPU the kernels are separate
    // shaders (wavefront) or parts of one shader (megakernel).
    //////////////////////////////////////////////////////////////////////////

    // All light paths; is executed on GPU in the generated class
    virtual void TraceLightPathBlock(uint tid, uint aIteration, uint aMaxDepth, uint a_passNum)
    {
        #pragma omp parallel for
        for(int pathIdx = 0; pathIdx < int(tid); pathIdx++)
            TraceLightPath(uint(pathIdx), aIteration, aMaxDepth);
    }

    void TraceLightPath(uint tid, uint aIteration, uint aMaxDepth)
    {
        SubPathState lightState;
        Rng          rng;
        Ray          ray;
        Isect        isect;
        uint         rayFlags;

        kernel_GenerateLightSample(tid, aIteration, &lightState, &rng, &rayFlags);

        //////////////////////////////////////////////////////////////////////////
        // Trace light path
        for(uint depth = 0; depth < aMaxDepth; depth++)
        {
            kernel_TraceLightRay(tid, &lightState, &ray, &isect, &rayFlags);
            kernel_LightHit(tid, &ray, &isect, &lightState, &rng, &rayFlags);
            if(IsDeadRay(rayFlags))
                break;
        }
    }

    //////////////////////////////////////////////////////////////////////////
    // Camera paths
    //////////////////////////////////////////////////////////////////////////

    // All camera paths; is executed on GPU in the generated class
    virtual void TraceCameraPathBlock(uint tid, uint aIteration, uint aMaxDepth, uint a_passNum)
    {
        #pragma omp parallel for
        for(int pathIdx = 0; pathIdx < int(tid); pathIdx++)
            TraceCameraPath(uint(pathIdx), aIteration, aMaxDepth);
    }

    void TraceCameraPath(uint tid, uint aIteration, uint aMaxDepth)
    {
        SubPathState cameraState;
        Rng          rng;
        Ray          ray;
        Isect        isect;
        Vec2f        screenSample;
        Vec3f        color;
        uint         rayFlags;

        kernel_GenerateCameraSample(tid, aIteration, &cameraState, &rng, &screenSample, &color, &rayFlags);

        //////////////////////////////////////////////////////////////////////
        // Trace camera path
        for(uint depth = 0; depth < aMaxDepth; depth++)
        {
            kernel_TraceCameraRay(tid, &cameraState, &ray, &isect, &color, &rayFlags);
            kernel_CameraHit(tid, &ray, &isect, &cameraState, &rng, &color, &rayFlags);
            if(IsDeadRay(rayFlags))
                break;
        }

        kernel_AddColor(tid, &screenSample, &color);
    }

    //////////////////////////////////////////////////////////////////////////
    // Hash grid of light vertices (it was class HashGrid; vectors can not be members of
    // structures on GPU, so the grid is a part of the renderer, building is done with kernels)
    //////////////////////////////////////////////////////////////////////////

    virtual void BuildHashGrid(uint aVertexCount, uint aCellCount)
    {
        kernel1D_GridBBox(aVertexCount);
        kernel1D_ClearCells(aCellCount);

        // set mCellEnds[x] to number of particles within x
        kernel1D_CountCells(aVertexCount);

        // run exclusive prefix sum to really get the cell starts
        // mCellEnds[x] is now where the cell starts
        std::exclusive_scan(mCellEnds.begin(), mCellEnds.end(), mCellEnds.begin(), 0);

        // now mCellEnds[x] points to the index right after the last
        // element of cell x
        kernel1D_FillCells(aVertexCount);
    }

protected:

    //////////////////////////////////////////////////////////////////////////
    // Kernels of light paths
    //////////////////////////////////////////////////////////////////////////

    void kernel_GenerateLightSample(uint tid, uint aIteration, SubPathState* aLightState, Rng* aRng, uint* aFlags)
    {
        *aFlags = 0;
        Rng rng = PathRng(tid, aIteration, 1);
        SubPathState lightState;
        GenerateLightSample(lightState, rng);

        mLightVertexCount[tid] = 0;
        *aLightState = lightState;
        *aRng        = rng;
    }

    void kernel_TraceLightRay(uint tid, const SubPathState* aLightState, Ray* aRay, Isect* aIsect, uint* aFlags)
    {
        if(IsDeadRay(*aFlags))
            return;
        const SubPathState lightState = *aLightState;

        // Offset ray origin instead of setting tmin due to numeric
        // issues in ray-sphere intersection. The isect.dist has to be
        // extended by this EPS_RAY after hit point is determined
        Ray ray(lightState.mOrigin + lightState.mDirection * EPS_RAY,
            lightState.mDirection, 0);
        Isect isect(1e36f);

        if(!Intersect(ray, isect))
        {
            *aFlags |= RAY_FLAG_IS_DEAD;
            return;
        }

        *aRay   = ray;
        *aIsect = isect;
    }

    void kernel_LightHit(uint tid, const Ray* aRay, const Isect* aIsect, SubPathState* aLightState, Rng* aRng, uint* aFlags)
    {
        if(IsDeadRay(*aFlags))
            return;
        Isect        isect      = *aIsect;
        SubPathState lightState = *aLightState;
        Rng          rng        = *aRng;

        const bool next = LightHit(tid, *aRay, isect, lightState, rng);

        *aLightState = lightState;
        *aRng        = rng;
        if(!next)
            *aFlags |= RAY_FLAG_IS_DEAD;
    }

    // Processes a hit point of a light path (the body of the light path loop of the original code)
    bool LightHit(
        uint         aPathIdx,
        const Ray    &ray,
        Isect        &isect,
        SubPathState &lightState,
        Rng          &rng)
    {
        const Vec3f hitPoint = ray.org + ray.dir * isect.dist;
        isect.dist += EPS_RAY;

        LightBSDF bsdf(ray, isect, GetMaterial(isect.matID), true);
        if(!bsdf.IsValid())
            return false;

        // Update the MIS quantities before storing them at the vertex.
        // These updates follow the initialization in GenerateLightSample() or
        // SampleScattering(), and together implement equations [tech. rep. (31)-(33)]
        // or [tech. rep. (34)-(36)], respectively.
        {
            // Infinite lights use MIS handled via solid angle integration,
            // so do not divide by the distance for such lights [tech. rep. Section 5.1]
            if(lightState.mPathLength > 1 || lightState.mIsFiniteLight == 1)
                lightState.dVCM *= Mis(Sqr(isect.dist));

            lightState.dVCM /= Mis(std::abs(bsdf.CosThetaFix()));
            lightState.dVC  /= Mis(std::abs(bsdf.CosThetaFix()));
            lightState.dVM  /= Mis(std::abs(bsdf.CosThetaFix()));
        }

        // Store vertex, unless BSDF is purely specular, which prevents
        // vertex connections and merging
        if(!bsdf.IsDelta() && (mUseVC || mUseVM))
        {
            LightVertex lightVertex;
            lightVertex.mHitpoint   = hitPoint;
            lightVertex.mThroughput = lightState.mThroughput;
            lightVertex.mPathLength = lightState.mPathLength;
            lightVertex.mBsdf       = bsdf;

            lightVertex.dVCM = lightState.dVCM;
            lightVertex.dVC  = lightState.dVC;
            lightVertex.dVM  = lightState.dVM;

            const uint vertexIdx = mLightVertexCount[aPathIdx]++;
            mLightVertices[aPathIdx * mMaxLightVertices + vertexIdx] = lightVertex;
            if(mUseVM)
                mLightVertexPos[aPathIdx * mMaxLightVertices + vertexIdx] = LiteMath::to_float4(hitPoint, 0.f);
        }

        // Connect to camera, unless BSDF is purely specular
        if(!bsdf.IsDelta() && (mUseVC || mLightTraceOnly))
        {
            if(lightState.mPathLength + 1 >= mMinPathLength)
                ConnectToCamera(lightState, hitPoint, bsdf);
        }

        // Terminate if the path would become too long after scattering
        if(lightState.mPathLength + 2 > mMaxPathLength)
            return false;

        // Continue random walk
        if(!SampleScattering(bsdf, hitPoint, lightState, rng))
            return false;

        ++lightState.mPathLength;
        return true;
    }

    //////////////////////////////////////////////////////////////////////////
    // Kernels of camera paths
    //////////////////////////////////////////////////////////////////////////

    void kernel_GenerateCameraSample(uint tid, uint aIteration, SubPathState* aCameraState, Rng* aRng,
                                     Vec2f* aScreenSample, Vec3f* aColor, uint* aFlags)
    {
        *aFlags = 0;
        Rng rng = PathRng(tid, aIteration, 0);
        SubPathState cameraState;
        const Vec2f screenSample = GenerateCameraSample(int(tid), cameraState, rng);

        *aCameraState  = cameraState;
        *aRng          = rng;
        *aScreenSample = screenSample;
        *aColor        = Vec3f(0.f);
    }

    void kernel_TraceCameraRay(uint tid, const SubPathState* aCameraState, Ray* aRay, Isect* aIsect, Vec3f* aColor, uint* aFlags)
    {
        if(IsDeadRay(*aFlags))
            return;
        const SubPathState cameraState = *aCameraState;
        Ray   ray;
        Isect isect;
        Vec3f color = *aColor;

        const bool hit = TraceCameraRay(cameraState, ray, isect, color);

        *aRay   = ray;
        *aIsect = isect;
        *aColor = color;
        if(!hit)
            *aFlags |= RAY_FLAG_IS_DEAD;
    }

    // Traces the ray of a camera path, adds radiance from environment if it is missed
    bool TraceCameraRay(
        const SubPathState &cameraState,
        Ray                &ray,
        Isect              &isect,
        Vec3f              &color) const
    {
        // Offset ray origin instead of setting tmin due to numeric
        // issues in ray-sphere intersection. The isect.dist has to be
        // extended by this EPS_RAY after hit point is determined
        ray = Ray(cameraState.mOrigin + cameraState.mDirection * EPS_RAY,
            cameraState.mDirection, 0);

        isect = Isect(1e36f);

        // Get radiance from environment
        if(!Intersect(ray, isect))
        {
            if(HasBackground())
            {
                if(cameraState.mPathLength >= mMinPathLength)
                {
                    color += cameraState.mThroughput *
                        GetLightRadiance(GetLight(mBackgroundID), cameraState,
                        Vec3f(0.f), ray.dir);
                }
            }

            return false;
        }

        return true;

    }

    void kernel_CameraHit(uint tid, const Ray* aRay, const Isect* aIsect, SubPathState* aCameraState, Rng* aRng, Vec3f* aColor, uint* aFlags)
    {
        if(IsDeadRay(*aFlags))
            return;
        Isect        isect       = *aIsect;
        SubPathState cameraState = *aCameraState;
        Rng          rng         = *aRng;
        Vec3f        color       = *aColor;

        const bool next = CameraHit(tid, *aRay, isect, cameraState, rng, color);

        *aCameraState = cameraState;
        *aRng         = rng;
        *aColor       = color;
        if(!next)
            *aFlags |= RAY_FLAG_IS_DEAD;
    }

    // Processes a hit point of a camera path (the body of the camera path loop of the original code)
    bool CameraHit(
        uint         aPathIdx,
        const Ray    &ray,
        Isect        &isect,
        SubPathState &cameraState,
        Rng          &rng,
        Vec3f        &color)
    {
        if(cameraState.mPathLength == 1)
            AddAovNormal(aPathIdx, ray.dir, isect.normal);

        const Vec3f hitPoint = ray.org + ray.dir * isect.dist;
        isect.dist += EPS_RAY;

        CameraBSDF bsdf(ray, isect, GetMaterial(isect.matID), false);
        if(!bsdf.IsValid())
            return false;

        // Update the MIS quantities, following the initialization in
        // GenerateLightSample() or SampleScattering(). Implement equations
        // [tech. rep. (31)-(33)] or [tech. rep. (34)-(36)], respectively.
        {
            cameraState.dVCM *= Mis(Sqr(isect.dist));
            cameraState.dVCM /= Mis(std::abs(bsdf.CosThetaFix()));
            cameraState.dVC  /= Mis(std::abs(bsdf.CosThetaFix()));
            cameraState.dVM  /= Mis(std::abs(bsdf.CosThetaFix()));
        }

        // Light source has been hit; terminate afterwards, since
        // our light sources do not have reflective properties
        if(isect.lightID >= 0)
        {
            const AbstractLight light = GetLight(isect.lightID);
        
            if(cameraState.mPathLength >= mMinPathLength)
            {
                color += cameraState.mThroughput *
                    GetLightRadiance(light, cameraState, hitPoint, ray.dir);
            }
            
            return false;
        }

        // Terminate if eye sub-path is too long for connections or merging
        if(cameraState.mPathLength >= mMaxPathLength)
            return false;

        ////////////////////////////////////////////////////////////////
        // Vertex connection: Connect to a light source
        if(!bsdf.IsDelta() && mUseVC)
        {
            if(cameraState.mPathLength + 1>= mMinPathLength)
            {
                color += cameraState.mThroughput *
                    DirectIllumination(cameraState, hitPoint, bsdf, rng);
            }
        }

        ////////////////////////////////////////////////////////////////
        // Vertex connection: Connect to light vertices
        if(!bsdf.IsDelta() && mUseVC)
        {
            // For VC, each light sub-path is assigned to a particular eye
            // sub-path, as in traditional BPT. It is also possible to
            // connect to vertices from any light path, but MIS should
            // be revisited.
            const Vec2i range(
                aPathIdx * mMaxLightVertices,
                aPathIdx * mMaxLightVertices + mLightVertexCount[aPathIdx]);

            for(int i = range.x; i < range.y; i++)
            {
                const LightVertex &lightVertex = mLightVertices[i];

                if(lightVertex.mPathLength + 1 +
                   cameraState.mPathLength < mMinPathLength)
                    continue;

                // Light vertices are stored in increasing path length
                // order; once we go above the max path length, we can
                // skip the rest
                if(lightVertex.mPathLength + 1 +
                   cameraState.mPathLength > mMaxPathLength)
                    break;

                color += cameraState.mThroughput * lightVertex.mThroughput *
                    ConnectVertices(lightVertex, bsdf, hitPoint, cameraState);
            }
        }

        ////////////////////////////////////////////////////////////////
        // Vertex merging: Merge with light vertices
        if(!bsdf.IsDelta() && mUseVM)
        {
            const Vec3f contrib = MergeWithLightVertices(hitPoint, bsdf, cameraState);
            color += cameraState.mThroughput * mVmNormalization * contrib;

            // PPM merges only at the first non-specular surface from camera
            if(mPpm) return false;
        }

        if(!SampleScattering(bsdf, hitPoint, cameraState, rng))
            return false;

        ++cameraState.mPathLength;
        return true;
    }

    void kernel_AddColor(uint tid, const Vec2f* aScreenSample, const Vec3f* aColor)
    {
        AddColor(*aScreenSample, *aColor);
    }

    //////////////////////////////////////////////////////////////////////////
    // Hash grid kernels
    //////////////////////////////////////////////////////////////////////////

    // Light vertex slots which are used by light paths of the current iteration
    bool IsLightVertexValid(uint aIndex) const
    {
        return (aIndex % mMaxLightVertices) < mLightVertexCount[aIndex / mMaxLightVertices];
    }

    void kernel1D_GridBBox(uint aVertexCount)
    {
        mBBoxMin = LiteMath::float4( 1e36f);
        mBBoxMax = LiteMath::float4(-1e36f);

        for(uint i = 0; i < aVertexCount; i++)
        {
            if(IsLightVertexValid(i))
            {
                const LiteMath::float4 pos = mLightVertexPos[i];
                mBBoxMin = LiteMath::min(mBBoxMin, pos);
                mBBoxMax = LiteMath::max(mBBoxMax, pos);
            }
        }
    }

    void kernel1D_ClearCells(uint aCellCount)
    {
        #pragma omp parallel for
        for(uint i = 0; i < aCellCount; i++)
            mCellEnds[i] = 0;
    }

    void kernel1D_CountCells(uint aVertexCount)
    {
        #pragma omp parallel for
        for(uint i = 0; i < aVertexCount; i++)
        {
            if(IsLightVertexValid(i))
            {
                const Vec3f pos = LiteMath::to_float3(mLightVertexPos[i]);
                InterlockedAdd(mCellEnds[GetCellIndex(pos)], 1);
            }
        }
    }

    void kernel1D_FillCells(uint aVertexCount)
    {
        #pragma omp parallel for
        for(uint i = 0; i < aVertexCount; i++)
        {
            if(IsLightVertexValid(i))
            {
                const Vec3f pos = LiteMath::to_float3(mLightVertexPos[i]);
                int targetIdx = 0;
                InterlockedAdd(mCellEnds[GetCellIndex(pos)], 1, targetIdx);
                mIndices[targetIdx] = int(i);
            }
        }
    }

    // Finds light vertices within radius around the camera hit point and merges them
    // (it was HashGrid::Process with RangeQuery)
    Vec3f MergeWithLightVertices(
        const Vec3f        &aCameraPosition,
        const CameraBSDF   &aCameraBsdf,
        const SubPathState &aCameraState) const
    {
        const Vec3f queryPos = aCameraPosition;
        Vec3f contrib(0.f);

        const Vec3f distMin = queryPos - LiteMath::to_float3(mBBoxMin);
        const Vec3f distMax = LiteMath::to_float3(mBBoxMax) - queryPos;
        for(int i=0; i<3; i++)
        {
            if(distMin[i] < 0.f) return contrib;
            if(distMax[i] < 0.f) return contrib;
        }

        const Vec3f cellPt = mInvCellSize * distMin;
        const Vec3f coordF(
            std::floor(cellPt.x),
            std::floor(cellPt.y),
            std::floor(cellPt.z));

        const int  px = int(coordF.x);
        const int  py = int(coordF.y);
        const int  pz = int(coordF.z);

        const Vec3f fractCoord = cellPt - coordF;

        const int  pxo = px + (fractCoord.x < 0.5f ? -1 : +1);
        const int  pyo = py + (fractCoord.y < 0.5f ? -1 : +1);
        const int  pzo = pz + (fractCoord.z < 0.5f ? -1 : +1);

        for(int j=0; j<8; j++)
        {
            Vec2i activeRange;
            switch(j)
            {
            case 0: activeRange = GetCellRange(GetCellIndex(Vec3i(px , py , pz ))); break;
            case 1: activeRange = GetCellRange(GetCellIndex(Vec3i(px , py , pzo))); break;
            case 2: activeRange = GetCellRange(GetCellIndex(Vec3i(px , pyo, pz ))); break;
            case 3: activeRange = GetCellRange(GetCellIndex(Vec3i(px , pyo, pzo))); break;
            case 4: activeRange = GetCellRange(GetCellIndex(Vec3i(pxo, py , pz ))); break;
            case 5: activeRange = GetCellRange(GetCellIndex(Vec3i(pxo, py , pzo))); break;
            case 6: activeRange = GetCellRange(GetCellIndex(Vec3i(pxo, pyo, pz ))); break;
            case 7: activeRange = GetCellRange(GetCellIndex(Vec3i(pxo, pyo, pzo))); break;
            }

            for(; activeRange.x < activeRange.y; activeRange.x++)
            {
                const int particleIndex   = mIndices[activeRange.x];
                const float distSqr =
                    LenSqr(queryPos - LiteMath::to_float3(mLightVertexPos[particleIndex]));

                if(distSqr <= mRadiusSqr)
                    contrib += MergeVertex(mLightVertices[particleIndex], aCameraBsdf, aCameraState);
            }
        }

        return contrib;
    }

    Vec2i GetCellRange(int aCellIndex) const
    {
        if(aCellIndex == 0) return Vec2i(0, mCellEnds[0]);
        return Vec2i(mCellEnds[aCellIndex-1], mCellEnds[aCellIndex]);
    }

    int GetCellIndex(const Vec3i &aCoord) const
    {
        uint x = uint(aCoord.x);
        uint y = uint(aCoord.y);
        uint z = uint(aCoord.z);

        return int(((x * 73856093) ^ (y * 19349663) ^
            (z * 83492791)) % uint(mCellEnds.size()));
    }

    int GetCellIndex(const Vec3f &aPoint) const
    {
        const Vec3f distMin = aPoint - LiteMath::to_float3(mBBoxMin);

        const Vec3f coordF(
            std::floor(mInvCellSize * distMin.x),
            std::floor(mInvCellSize * distMin.y),
            std::floor(mInvCellSize * distMin.z));

        const Vec3i coordI  = Vec3i(int(coordF.x), int(coordF.y), int(coordF.z));

        return GetCellIndex(coordI);
    }


    // Mis power, we use balance heuristic
    float Mis(float aPdf) const
    {
        //return std::pow(aPdf, /*power*/);
        return aPdf;
    }

    //////////////////////////////////////////////////////////////////////////
    // Camera tracing methods
    //////////////////////////////////////////////////////////////////////////

    // Generates new camera sample given a pixel index
    Vec2f GenerateCameraSample(
        const int    aPixelIndex,
        SubPathState &oCameraState,
        Rng          &aRng)
    {
        const Camera &camera = mCamera;
        const int resX = int(camera.mResolution.x);

        // Determine pixel (x, y)
        const int x = aPixelIndex % resX;
        const int y = aPixelIndex / resX;

        // Jitter pixel position
        const Vec2f sample = Vec2f(float(x), float(y)) + aRng.GetVec2f();

        // Generate ray
        const Ray primaryRay = camera.GenerateRay(sample);

        // Compute pdf conversion factor from area on image plane to solid angle on ray
        const float cosAtCamera = Dot(camera.mForward, primaryRay.dir);
        const float imagePointToCameraDist = camera.mImagePlaneDist / cosAtCamera;
        const float imageToSolidAngleFactor = Sqr(imagePointToCameraDist) / cosAtCamera;

        // We put the virtual image plane at such a distance from the camera origin
        // that the pixel area is one and thus the image plane sampling pdf is 1.
        // The solid angle ray pdf is then equal to the conversion factor from
        // image plane area density to ray solid angle density
        const float cameraPdfW = imageToSolidAngleFactor;

        oCameraState.mOrigin       = primaryRay.org;
        oCameraState.mDirection    = primaryRay.dir;
        oCameraState.mThroughput   = Vec3f(1.f);

        oCameraState.mPathLength   = 1;
        oCameraState.mSpecularPath = 1;

        // Eye sub-path MIS quantities. Implements [tech. rep. (31)-(33)] partially.
        // The evaluation is completed after tracing the camera ray in the eye sub-path loop.
        oCameraState.dVCM = Mis(mLightSubPathCount / cameraPdfW);
        oCameraState.dVC  = 0;
        oCameraState.dVM  = 0;

        return sample;
    }

    // Returns the radiance of a light source when hit by a random ray,
    // multiplied by MIS weight. Can be used for both Background and Area lights.
    //
    // For Background lights:
    //    Has to be called BEFORE updating the MIS quantities.
    //    Value of aHitpoint is irrelevant (passing Vec3f(0.f))
    //
    // For Area lights:
    //    Has to be called AFTER updating the MIS quantities.
    Vec3f GetLightRadiance(
        const AbstractLight &aLight,
        const SubPathState  &aCameraState,
        const Vec3f         &aHitpoint,
        const Vec3f         &aRayDirection) const
    {
        // We sample lights uniformly
        const int   lightCount    = GetLightCount();
        const float lightPickProb = 1.f / lightCount;

        float directPdfA, emissionPdfW;
        const Vec3f radiance = aLight.GetRadiance(mSceneSphere,
            aRayDirection, aHitpoint, &directPdfA, &emissionPdfW);

        if(IsZero(radiance))
            return Vec3f(0.f);

        // If we see light source directly from camera, no weighting is required
        if(aCameraState.mPathLength == 1)
            return radiance;

        // When using only vertex merging, we want purely specular paths
        // to give radiance (cannot get it otherwise). Rest is handled
        // by merging and we should return 0.
        if(mUseVM && !mUseVC)
            return aCameraState.mSpecularPath ? radiance : Vec3f(0.f);

        directPdfA   *= lightPickProb;
        emissionPdfW *= lightPickProb;

        // Partial eye sub-path MIS weight [tech. rep. (43)].
        // If the last hit was specular, then dVCM == 0.
        const float wCamera = Mis(directPdfA) * aCameraState.dVCM +
            Mis(emissionPdfW) * aCameraState.dVC;

        // Partial light sub-path weight is 0 [tech. rep. (42)].

        // Full path MIS weight [tech. rep. (37)].
        const float misWeight = 1.f / (1.f + wCamera);
        
        return misWeight * radiance;
    }

    // Connects camera vertex to randomly chosen light point.
    // Returns emitted radiance multiplied by path MIS weight.
    // Has to be called AFTER updating the MIS quantities.
    Vec3f DirectIllumination(
        const SubPathState &aCameraState,
        const Vec3f        &aHitpoint,
        const CameraBSDF   &aBsdf,
        Rng                &aRng) const
    {
        // We sample lights uniformly
        const int   lightCount    = GetLightCount();
        const float lightPickProb = 1.f / lightCount;

        const int   lightID       = int(aRng.GetFloat() * lightCount);
        const Vec2f rndPosSamples = aRng.GetVec2f();

        const AbstractLight light = GetLight(lightID);

        Vec3f directionToLight;
        float distance;
        float directPdfW, emissionPdfW, cosAtLight;
        const Vec3f radiance = light.Illuminate(mSceneSphere, aHitpoint,
            rndPosSamples, directionToLight, distance, directPdfW,
            &emissionPdfW, &cosAtLight);

        // If radiance == 0, other values are undefined, so have to early exit
        if(IsZero(radiance))
            return Vec3f(0.f);

        float bsdfDirPdfW, bsdfRevPdfW, cosToLight;
        const Vec3f bsdfFactor = aBsdf.Evaluate(
            directionToLight, cosToLight, &bsdfDirPdfW, &bsdfRevPdfW);

        if(IsZero(bsdfFactor))
            return Vec3f(0.f);

        const float continuationProbability = aBsdf.ContinuationProb();
        
        // If the light is delta light, we can never hit it
        // by BSDF sampling, so the probability of this path is 0
        bsdfDirPdfW *= light.IsDelta() ? 0.f : continuationProbability;

        bsdfRevPdfW *= continuationProbability;

        // Partial light sub-path MIS weight [tech. rep. (44)].
        // Note that wLight is a ratio of area pdfs. But since both are on the
        // light source, their distance^2 and cosine terms cancel out.
        // Therefore we can write wLight as a ratio of solid angle pdfs,
        // both expressed w.r.t. the same shading point.
        const float wLight = Mis(bsdfDirPdfW / (lightPickProb * directPdfW));

        // Partial eye sub-path MIS weight [tech. rep. (45)].
        //
        // In front of the sum in the parenthesis we have Mis(ratio), where
        //    ratio = emissionPdfA / directPdfA,
        // with emissionPdfA being the product of the pdfs for choosing the
        // point on the light source and sampling the outgoing direction.
        // What we are given by the light source instead are emissionPdfW
        // and directPdfW. Converting to area pdfs and plugging into ratio:
        //    emissionPdfA = emissionPdfW * cosToLight / dist^2
        //    directPdfA   = directPdfW * cosAtLight / dist^2
        //    ratio = (emissionPdfW * cosToLight / dist^2) / (directPdfW * cosAtLight / dist^2)
        //    ratio = (emissionPdfW * cosToLight) / (directPdfW * cosAtLight)
        //
        // Also note that both emissionPdfW and directPdfW should be
        // multiplied by lightPickProb, so it cancels out.
        const float wCamera = Mis(emissionPdfW * cosToLight / (directPdfW * cosAtLight)) * (
            mMisVmWeightFactor + aCameraState.dVCM + aCameraState.dVC * Mis(bsdfRevPdfW));

        // Full path MIS weight [tech. rep. (37)]
        const float misWeight = 1.f / (wLight + 1.f + wCamera);

        const Vec3f contrib =
            (misWeight * cosToLight / (lightPickProb * directPdfW)) * (radiance * bsdfFactor);

        if(IsZero(contrib) || Occluded(aHitpoint, directionToLight, distance))
            return Vec3f(0.f);

        return contrib;
    }

    // Connects an eye and a light vertex. Result multiplied by MIS weight, but
    // not multiplied by vertex throughputs. Has to be called AFTER updating MIS
    // constants. 'direction' is FROM eye TO light vertex.
    Vec3f ConnectVertices(
        const LightVertex  &aLightVertex,
        const CameraBSDF   &aCameraBsdf,
        const Vec3f        &aCameraHitpoint,
        const SubPathState &aCameraState) const
    {
        // Get the connection
        Vec3f direction   = aLightVertex.mHitpoint - aCameraHitpoint;
        const float dist2 = LenSqr(direction);
        float  distance   = std::sqrt(dist2);
        direction        /= distance;

        // Evaluate BSDF at camera vertex
        float cosCamera, cameraBsdfDirPdfW, cameraBsdfRevPdfW;
        const Vec3f cameraBsdfFactor = aCameraBsdf.Evaluate(
            direction, cosCamera, &cameraBsdfDirPdfW,
            &cameraBsdfRevPdfW);

        if(IsZero(cameraBsdfFactor))
            return Vec3f(0.f);

        // Camera continuation probability (for Russian roulette)
        const float cameraCont = aCameraBsdf.ContinuationProb();
        cameraBsdfDirPdfW *= cameraCont;
        cameraBsdfRevPdfW *= cameraCont;

        // Evaluate BSDF at light vertex
        float cosLight, lightBsdfDirPdfW, lightBsdfRevPdfW;
        const Vec3f lightBsdfFactor = aLightVertex.mBsdf.Evaluate(
            -direction, cosLight, &lightBsdfDirPdfW,
            &lightBsdfRevPdfW);

        if(IsZero(lightBsdfFactor))
            return Vec3f(0.f);

        // Light continuation probability (for Russian roulette)
        const float lightCont = aLightVertex.mBsdf.ContinuationProb();
        lightBsdfDirPdfW *= lightCont;
        lightBsdfRevPdfW *= lightCont;

        // Compute geometry term
        const float geometryTerm = cosLight * cosCamera / dist2;
        if(geometryTerm < 0)
            return Vec3f(0.f);

        // Convert pdfs to area pdf
        const float cameraBsdfDirPdfA = PdfWtoA(cameraBsdfDirPdfW, distance, cosLight);
        const float lightBsdfDirPdfA  = PdfWtoA(lightBsdfDirPdfW,  distance, cosCamera);

        // Partial light sub-path MIS weight [tech. rep. (40)]
        const float wLight = Mis(cameraBsdfDirPdfA) * (
            mMisVmWeightFactor + aLightVertex.dVCM + aLightVertex.dVC * Mis(lightBsdfRevPdfW));

        // Partial eye sub-path MIS weight [tech. rep. (41)]
        const float wCamera = Mis(lightBsdfDirPdfA) * (
            mMisVmWeightFactor + aCameraState.dVCM + aCameraState.dVC * Mis(cameraBsdfRevPdfW));

        // Full path MIS weight [tech. rep. (37)]
        const float misWeight = 1.f / (wLight + 1.f + wCamera);

        const Vec3f contrib = (misWeight * geometryTerm) * cameraBsdfFactor * lightBsdfFactor;

        if(IsZero(contrib) || Occluded(aCameraHitpoint, direction, distance))
            return Vec3f(0.f);

        return contrib;
    }

    //////////////////////////////////////////////////////////////////////////
    // Light tracing methods
    //////////////////////////////////////////////////////////////////////////

    // Samples light emission
    void GenerateLightSample(SubPathState &oLightState, Rng &aRng) const
    {
        // We sample lights uniformly
        const int   lightCount    = GetLightCount();
        const float lightPickProb = 1.f / lightCount;

        const int   lightID       = int(aRng.GetFloat() * lightCount);
        const Vec2f rndDirSamples = aRng.GetVec2f();
        const Vec2f rndPosSamples = aRng.GetVec2f();

        const AbstractLight light = GetLight(lightID);

        float emissionPdfW, directPdfA, cosLight;
        oLightState.mThroughput = light.Emit(mSceneSphere, rndDirSamples, rndPosSamples,
            oLightState.mOrigin, oLightState.mDirection,
            emissionPdfW, &directPdfA, &cosLight);

        emissionPdfW *= lightPickProb;
        directPdfA   *= lightPickProb;

        oLightState.mThroughput    /= emissionPdfW;
        oLightState.mPathLength    = 1;
        oLightState.mIsFiniteLight = light.IsFinite() ? 1 : 0;

        // Light sub-path MIS quantities. Implements [tech. rep. (31)-(33)] partially.
        // The evaluation is completed after tracing the emission ray in the light sub-path loop.
        // Delta lights are handled as well [tech. rep. (48)-(50)].
        {
            oLightState.dVCM = Mis(directPdfA / emissionPdfW);

            if(!light.IsDelta())
            {
                const float usedCosLight = light.IsFinite() ? cosLight : 1.f;
                oLightState.dVC = Mis(usedCosLight / emissionPdfW);
            }
            else
            {
                oLightState.dVC = 0.f;
            }

            oLightState.dVM = oLightState.dVC * mMisVcWeightFactor;
        }
    }

    // Computes contribution of light sample to camera by splatting is onto the
    // framebuffer. Multiplies by throughput (obviously, as nothing is returned).
    void ConnectToCamera(
        const SubPathState &aLightState,
        const Vec3f        &aHitpoint,
        const LightBSDF    &aBsdf)
    {
        const Camera &camera    = mCamera;
        Vec3f directionToCamera = camera.mPosition - aHitpoint;

        // Check point is in front of camera
        if(Dot(camera.mForward, -directionToCamera) <= 0.f)
            return;

        // Check it projects to the screen (and where)
        const Vec2f imagePos = camera.WorldToRaster(aHitpoint);
        if(!camera.CheckRaster(imagePos))
            return;

        // Compute distance and normalize direction to camera
        const float distEye2 = LenSqr(directionToCamera);
        const float distance = std::sqrt(distEye2);
        directionToCamera   /= distance;

        // Get the BSDF
        float cosToCamera, bsdfDirPdfW, bsdfRevPdfW;
        const Vec3f bsdfFactor = aBsdf.Evaluate(
            directionToCamera, cosToCamera, &bsdfDirPdfW, &bsdfRevPdfW);

        if(IsZero(bsdfFactor))
            return;

        bsdfRevPdfW *= aBsdf.ContinuationProb();

        // Compute pdf conversion factor from image plane area to surface area
        const float cosAtCamera = Dot(camera.mForward, -directionToCamera);
        const float imagePointToCameraDist = camera.mImagePlaneDist / cosAtCamera;
        const float imageToSolidAngleFactor = Sqr(imagePointToCameraDist) / cosAtCamera;
        const float imageToSurfaceFactor = imageToSolidAngleFactor * std::abs(cosToCamera) / Sqr(distance);

        // We put the virtual image plane at such a distance from the camera origin
        // that the pixel area is one and thus the image plane sampling pdf is 1.
        // The area pdf of aHitpoint as sampled from the camera is then equal to
        // the conversion factor from image plane area density to surface area density
        const float cameraPdfA = imageToSurfaceFactor;

        // Partial light sub-path weight [tech. rep. (46)]. Note the division by
        // mLightPathCount, which is the number of samples this technique uses.
        // This division also appears a few lines below in the framebuffer accumulation.
        const float wLight = Mis(cameraPdfA / mLightSubPathCount) * (
            mMisVmWeightFactor + aLightState.dVCM + aLightState.dVC * Mis(bsdfRevPdfW));

        // Partial eye sub-path weight is 0 [tech. rep. (47)]

        // Full path MIS weight [tech. rep. (37)]. No MIS for traditional light tracing.
        const float misWeight = mLightTraceOnly ? 1.f : (1.f / (wLight + 1.f));

        const float surfaceToImageFactor = 1.f / imageToSurfaceFactor;

        // We divide the contribution by surfaceToImageFactor to convert the (already
        // divided) pdf from surface area to image plane area, w.r.t. which the
        // pixel integral is actually defined. We also divide by the number of samples
        // this technique makes, which is equal to the number of light sub-paths
        const Vec3f contrib = misWeight * aLightState.mThroughput * bsdfFactor /
            (mLightSubPathCount * surfaceToImageFactor);

        if(!IsZero(contrib))
        {
            if(Occluded(aHitpoint, directionToCamera, distance))
                return;

            AddColor(imagePos, contrib);
        }
    }

    // Samples a scattering direction camera/light sample according to BSDF.
    // Returns false for termination
    bool SampleScattering(
        const BSDF         &aBsdf,
        const Vec3f        &aHitPoint,
        SubPathState       &aoState,
        Rng                &aRng) const
    {
        // x,y for direction, z for component. No rescaling happens
        Vec3f rndTriplet  = aRng.GetVec3f();
        float bsdfDirPdfW, cosThetaOut;
        uint  sampledEvent;

        Vec3f bsdfFactor = aBsdf.Sample(rndTriplet, aoState.mDirection,
            bsdfDirPdfW, cosThetaOut, &sampledEvent);

        if(IsZero(bsdfFactor))
            return false;

        // If we sampled specular event, then the reverse probability
        // cannot be evaluated, but we know it is exactly the same as
        // forward probability, so just set it. If non-specular event happened,
        // we evaluate the pdf
        float bsdfRevPdfW = bsdfDirPdfW;
        if((sampledEvent & LightBSDF::kSpecular) == 0)
            bsdfRevPdfW = aBsdf.Pdf(aoState.mDirection, true);

        // Russian roulette
        const float contProb = aBsdf.ContinuationProb();
        if(aRng.GetFloat() > contProb)
            return false;

        bsdfDirPdfW *= contProb;
        bsdfRevPdfW *= contProb;

        // Sub-path MIS quantities for the next vertex. Only partial - the
        // evaluation is completed when the actual hit point is known,
        // i.e. after tracing the ray, in the sub-path loop.

        if(sampledEvent & LightBSDF::kSpecular)
        {
            // Specular scattering case [tech. rep. (53)-(55)] (partially, as noted above)
            aoState.dVCM = 0.f;
            //aoState.dVC *= Mis(cosThetaOut / bsdfDirPdfW) * Mis(bsdfRevPdfW);
            //aoState.dVM *= Mis(cosThetaOut / bsdfDirPdfW) * Mis(bsdfRevPdfW);
#ifndef KERNEL_SLICER
            assert(bsdfDirPdfW == bsdfRevPdfW);
#endif
            aoState.dVC *= Mis(cosThetaOut);
            aoState.dVM *= Mis(cosThetaOut);

            aoState.mSpecularPath &= 1;
        }
        else
        {
            // Implements [tech. rep. (34)-(36)] (partially, as noted above)
            aoState.dVC = Mis(cosThetaOut / bsdfDirPdfW) * (
                aoState.dVC * Mis(bsdfRevPdfW) +
                aoState.dVCM + mMisVmWeightFactor);

            aoState.dVM = Mis(cosThetaOut / bsdfDirPdfW) * (
                aoState.dVM * Mis(bsdfRevPdfW) +
                aoState.dVCM * mMisVcWeightFactor + 1.f);

            aoState.dVCM = Mis(1.f / bsdfDirPdfW);

            aoState.mSpecularPath &= 0;
        }

        aoState.mOrigin  = aHitPoint;
        aoState.mThroughput *= bsdfFactor * (cosThetaOut / bsdfDirPdfW);
        
        return true;
    }

protected:

    bool  mUseVM;             // Vertex merging (of some form) is used
    bool  mUseVC;             // Vertex connection (BPT) is used
    bool  mLightTraceOnly;    // Do only light tracing
    bool  mPpm;               // Do PPM, same terminates camera after first merge

    float mRadiusAlpha;       // Radius reduction rate parameter
    float mBaseRadius;        // Initial merging radius
    float mMisVmWeightFactor; // Weight of vertex merging (used in VC)
    float mMisVcWeightFactor; // Weight of vertex connection (used in VM)
    float mScreenPixelCount;  // Number of pixels
    float mLightSubPathCount; // Number of light sub-paths
    float mVmNormalization;   // 1 / (Pi * radius^2 * light_path_count)

    // Light vertices of path [x] are stored in slots [x*mMaxLightVertices, x*mMaxLightVertices + mLightVertexCount[x])
    uint                     mMaxLightVertices;
    std::vector<LightVertex> mLightVertices;    //!< Stored light vertices
    std::vector<LiteMath::float4> mLightVertexPos; //!< Positions of light vertices for the hash grid (compact for random reads)
    std::vector<uint>        mLightVertexCount; //!< Number of light vertices of each light path

    // Hash grid
    LiteMath::float4 mBBoxMin;
    LiteMath::float4 mBBoxMax;
    std::vector<int> mIndices;
    std::vector<int> mCellEnds;

    float mRadius;
    float mRadiusSqr;
    float mCellSize;
    float mInvCellSize;
};

#endif //__VERTEXCM_H__
