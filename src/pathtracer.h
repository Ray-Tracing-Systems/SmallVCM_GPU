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

#ifndef __PATHTRACER_H__
#define __PATHTRACER_H__

#include <vector>
#include <cmath>
#include "renderer.h"
#include "bsdf.h"
#include "rng.h"

class PathTracer : public AbstractRenderer
{
public:

    PathTracer(
        const Scene& aScene,
        int aSeed = 1234
    ) :
        AbstractRenderer(aScene, aSeed)
    {}

    virtual void RunIteration(int aIteration)
    {
        const int resX = int(mCamera.mResolution.x);
        const int resY = int(mCamera.mResolution.y);

        if(aIteration % int(mSamplesPerPass) == 0) // a pass gives mSamplesPerPass samples of every pixel
            TracePathBlock(uint(resX * resY), uint(aIteration), mMaxPathLength, 1);

        mIterations++;
    }

    uint mSamplesPerPass = 1; // subgroup size in the GPU variant with persistent threads

    // All pixels; is executed on GPU in the generated class
    virtual void TracePathBlock(uint tid, uint aIteration, uint aMaxDepth, uint a_passNum)
    {
        #pragma omp parallel for
        for(int pixID = 0; pixID < int(tid); pixID++)
            TracePath(uint(pixID), aIteration, aMaxDepth);
    }

    // Path of one pixel. On GPU the kernels are separate shaders (wavefront) or parts of one shader (megakernel)
    void TracePath(uint tid, uint aIteration, uint aMaxDepth)
    {
        for(uint iter = 0; iter < RTVPersistent_Iters(); iter++) // pixels of a thread with persistent threads (1 on CPU)
        {
            RTVPersistent_SetIter(iter);

            PathState state;
            Ray       ray;
            Isect     isect;
            Rng       rng;
            uint      hit;
            uint      rayFlags;

            kernel_GeneratePath(tid, aIteration, iter, &state, &ray, &rng, &rayFlags);

            for(uint depth = 0; depth < aMaxDepth; depth++)
            {
                kernel_RayTrace(tid, &ray, &isect, &hit, &rayFlags);
                kernel_NextBounce(tid, &hit, &isect, &state, &ray, &rng, &rayFlags);
                if(IsDeadRay(rayFlags))
                    break;
            }

            kernel_AddColor(tid, &state);
        }
    }

public: // nested types are used by the generated class (kernel_slicer)

    struct PathState
    {
        Vec2f sample;
        Vec3f pathWeight;
        Vec3f color;
        uint  pathLength;
        float lastPdfW;
        uint  lastSpecular; // uint: same layout in C++ and GPU buffers
    };

protected:

    void kernel_GeneratePath(uint tid, uint aIteration, uint aIter, PathState* aState, Ray* aRay, Rng* aRng, uint* aFlags)
    {
        *aFlags = 0;
        const int resX = int(mCamera.mResolution.x);
        const int pixID = int(RTVPersistent_ThreadId(tid));
        Rng rng = PathRng(tid, aIteration + aIter, 0);

        const int x = pixID % resX;
        const int y = pixID / resX;

        const Vec2f sample = Vec2f(float(x), float(y)) + rng.GetVec2f();

        Ray   ray = mCamera.GenerateRay(sample);

        PathState state;
        state.sample       = sample;
        state.pathWeight   = Vec3f(1.f);
        state.color        = Vec3f(0.f);
        state.pathLength   = 1;
        state.lastSpecular = 1;
        state.lastPdfW     = 1;

        *aState = state;
        *aRay   = ray;
        *aRng   = rng;
    }

    void kernel_RayTrace(uint tid, const Ray* aRay, Isect* aIsect, uint* aHit, const uint* aFlags)
    {
        if(IsDeadRay(*aFlags))
            return;
        const Ray ray = *aRay;
        Isect isect;
        isect.dist = 1e36f;

        *aHit   = Intersect(ray, isect) ? 1 : 0;
        *aIsect = isect;
    }

    void kernel_NextBounce(uint tid, const uint* aHit, const Isect* aIsect, PathState* aState, Ray* aRay, Rng* aRng, uint* aFlags)
    {
        if(IsDeadRay(*aFlags))
            return;
        PathState state = *aState;
        Ray       ray   = *aRay;
        Isect     isect = *aIsect;
        Rng       rng   = *aRng;

        if(*aHit != 0 && state.pathLength == 1)
            AddAovNormal(RTVPersistent_ThreadId(tid), ray.dir, isect.normal);

        const bool next = NextBounce(*aHit != 0, ray, isect, rng, state.pathWeight, state.color,
            state.pathLength, state.lastSpecular, state.lastPdfW);

        *aState = state;
        *aRay   = ray;
        *aRng   = rng;
        if(!next)
            *aFlags |= RAY_FLAG_IS_DEAD;
    }

    void kernel_AddColor(uint tid, const PathState* aState)
    {
        const Vec3f color = Vec3f(RTVPersistent_ReduceAdd1f(aState->color.x), RTVPersistent_ReduceAdd1f(aState->color.y),
                                  RTVPersistent_ReduceAdd1f(aState->color.z)); // sum over the threads of the pixel
        if(RTVPersistent_IsFirst())
            AddColor(aState->sample, color);
    }

    // One step of the path (the body of the path loop of the original code); returns false for termination
    bool NextBounce(
        bool  aHit,
        Ray   &ray,
        Isect &isect,
        Rng   &rng,
        Vec3f &pathWeight,
        Vec3f &color,
        uint  &pathLength,
        uint  &lastSpecular,
        float &lastPdfW)
    {
        // We sample lights uniformly
        const int   lightCount    = GetLightCount();
        const float lightPickProb = 1.f / lightCount;

        if(!aHit)
        {
            if(pathLength < mMinPathLength)
                return false;

            if(!HasBackground())
                return false;
            const AbstractLight background = GetLight(mBackgroundID);
            // For background we cheat with the A/W suffixes,
            // and GetRadiance actually returns W instead of A
            float directPdfW;
            Vec3f contrib = background.GetRadiance(mSceneSphere,
                ray.dir, Vec3f(0.f), &directPdfW);
            if(IsZero(contrib))
                return false;

            float misWeight = 1.f;
            if(pathLength > 1 && !lastSpecular)
            {
                misWeight = Mis2(lastPdfW, directPdfW * lightPickProb);
            }

            color += pathWeight * misWeight * contrib;
            return false;
        }

        Vec3f hitPoint = ray.org + ray.dir * isect.dist;
        isect.dist += EPS_RAY;

        BSDF bsdf(ray, isect, GetMaterial(isect.matID), false);
        if(!bsdf.IsValid())
            return false;

        // directly hit some light, lights do not reflect
        if(isect.lightID >= 0)
        {
            if(pathLength < mMinPathLength)
                return false;

            const AbstractLight light = GetLight(isect.lightID);
            float directPdfA;
            Vec3f contrib = light.GetRadiance(mSceneSphere,
                ray.dir, hitPoint, &directPdfA);
            if(IsZero(contrib))
                return false;

            float misWeight = 1.f;
            if(pathLength > 1 && !lastSpecular)
            {
                const float directPdfW = PdfAtoW(directPdfA, isect.dist,
                    bsdf.CosThetaFix());
                misWeight = Mis2(lastPdfW, directPdfW * lightPickProb);
            }

            color += pathWeight * misWeight * contrib;
            return false;
        }

        if(pathLength >= mMaxPathLength)
            return false;

        if(bsdf.ContinuationProb() == 0)
            return false;

        // next event estimation
        if(!bsdf.IsDelta() && pathLength + 1 >= mMinPathLength)
        {
            int lightID = int(rng.GetFloat() * lightCount);
            const AbstractLight light = GetLight(lightID);

            Vec3f directionToLight;
            float distance, directPdfW;
            Vec3f radiance = light.Illuminate(mSceneSphere, hitPoint,
                rng.GetVec2f(), directionToLight, distance, directPdfW);

            if(!IsZero(radiance))
            {
                float bsdfPdfW, cosThetaOut;
                const Vec3f factor = bsdf.Evaluate(
                    directionToLight, cosThetaOut, &bsdfPdfW);

                if(!IsZero(factor))
                {
                    float weight = 1.f;
                    if(!light.IsDelta())
                    {
                        const float contProb = bsdf.ContinuationProb();
                        bsdfPdfW *= contProb;
                        weight = Mis2(directPdfW * lightPickProb, bsdfPdfW);
                    }

                    Vec3f contrib = (weight * cosThetaOut / (lightPickProb * directPdfW)) *
                        (radiance * factor);

                    if(!Occluded(hitPoint, directionToLight, distance))
                    {
                        color += pathWeight * contrib;
                    }
                }
            }
        }

        // continue random walk
        {
            Vec3f rndTriplet = rng.GetVec3f();
            float pdf, cosThetaOut;
            uint  sampledEvent;

            Vec3f factor = bsdf.Sample(rndTriplet, ray.dir,
                pdf, cosThetaOut, &sampledEvent);

            if(IsZero(factor))
                return false;

            // Russian roulette
            const float contProb = bsdf.ContinuationProb();

            lastSpecular = ((sampledEvent & BSDF::kSpecular) != 0) ? 1 : 0;
            lastPdfW     = pdf * contProb;

            if(contProb < 1.f)
            {
                if(rng.GetFloat() > contProb)
                {
                    return false;
                }
                pdf *= contProb;
            }

            pathWeight *= factor * (cosThetaOut / pdf);
            // We offset ray origin instead of setting tmin due to numeric
            // issues in ray-sphere intersection. The isect.dist has to be
            // extended by this EPS_RAY after hitpoint is determined
            ray.org    = hitPoint + EPS_RAY * ray.dir;
            ray.tmin   = 0.f;
            isect.dist = 1e36f;
        }

        ++pathLength;
        return true;
    }

    // Mis power (1 for balance heuristic)
    float Mis(float aPdf) const
    {
        return aPdf;
    }

    // Mis weight for 2 pdfs
    float Mis2(
        float aSamplePdf,
        float aOtherPdf) const
    {
        return Mis(aSamplePdf) / (Mis(aSamplePdf) + Mis(aOtherPdf));
    }

};

#endif //__PATHTRACER_H__
