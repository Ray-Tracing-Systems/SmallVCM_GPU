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

#ifndef __RENDERER_H__
#define __RENDERER_H__

#include <vector>
#include <cmath>
#include "scene.h"
#include "rng.h"
#ifndef KERNEL_SLICER
#include "framebuffer.h"
#endif

using LiteMath::InterlockedAdd;

// Flags of a path (as in HydraCore3): a terminated path is marked dead, kernels of the path loop skip it
static constexpr uint RAY_FLAG_IS_DEAD = 0x80000000u;
static inline bool IsDeadRay(uint aFlags) { return (aFlags & RAY_FLAG_IS_DEAD) != 0; }

// The renderer is derived from the scene, so on GPU the scene data are members of the renderer.
// RunIteration() is host code, it calls ...Block() functions, which are implemented with
// kernels and are executed on GPU in the generated class.
class AbstractRenderer : public Scene
{
public:

    AbstractRenderer(const Scene& aScene, int aSeed) : Scene(aScene)
    {
        mMinPathLength = 0;
        mMaxPathLength = 2;
        mIterations = 0;
        mBaseSeed = uint(aSeed);
        mColor.resize(3 * int(aScene.mCamera.mResolution.x) * int(aScene.mCamera.mResolution.y), 0.f);
        mAovNormal.resize(mColor.size(), 0.f);
#ifndef KERNEL_SLICER
        m_pAccelStruct = std::shared_ptr<ISceneObject>(CreateSceneRT(mAccelImpl.c_str()), [](ISceneObject *p) { DeleteSceneRT(p); });
#endif
    }

    virtual ~AbstractRenderer(){ m_pAccelStruct = nullptr; }

    virtual void RunIteration(int aIteration) = 0;

    // Builds the acceleration structure and allocates memory which depends on settings (mMaxPathLength).
    // Is called after the settings and before the first iteration (on GPU before CommitDeviceData).
#ifndef KERNEL_SLICER
    virtual void Prepare() { CommitGeometry(); }
#endif

    // Are overriden in generated GPU classes
    virtual void CommitDeviceData() {}
    virtual void UpdateMembersPlainData() {}
    virtual void GetExecutionTime(const char* a_funcName, float a_out[4]) {}

#ifndef KERNEL_SLICER
    void GetFramebuffer(Framebuffer& oFramebuffer)
    {
        std::vector<float> color(mColor.size());
        CopyColor(color.data(), uint(color.size()));

        const int resX = int(mCamera.mResolution.x);
        const int resY = int(mCamera.mResolution.y);
        oFramebuffer.Setup(mCamera.mResolution);
        for(int i = 0; i < resX * resY; i++)
            oFramebuffer.AddColor(Vec2f(float(i % resX), float(i / resX)), Vec3f(color[3*i+0], color[3*i+1], color[3*i+2]));

        if(mIterations > 0)
            oFramebuffer.Scale(1.f / mIterations);
    }

    //! Normal at the first hit of camera paths averaged over iterations
    void GetAovNormal(Framebuffer& oFramebuffer)
    {
        std::vector<float> normal(mAovNormal.size());
        CopyAovNormal(normal.data(), uint(normal.size()));

        const int resX = int(mCamera.mResolution.x);
        const int resY = int(mCamera.mResolution.y);
        oFramebuffer.Setup(mCamera.mResolution);
        for(int i = 0; i < resX * resY; i++)
            oFramebuffer.AddColor(Vec2f(float(i % resX), float(i / resX)), Vec3f(normal[3*i+0], normal[3*i+1], normal[3*i+2]));

        if(mIterations > 0)
            oFramebuffer.Scale(1.f / mIterations);
    }
#endif

    //! Whether this renderer was used at all
    bool WasUsed() const { return mIterations > 0; }

    virtual void CopyColor(float* a_out [[size("a_size")]], uint a_size) { kernel1D_CopyColor(a_out, a_size); }
    virtual void CopyAovNormal(float* a_out [[size("a_size")]], uint a_size) { kernel1D_CopyAovNormal(a_out, a_size); }

public:

    uint         mMaxPathLength;
    uint         mMinPathLength;

protected:

    // Accumulation of the framebuffer, several paths may add to one pixel at the same time
    void AddColor(
        const Vec2f& aSample,
        const Vec3f& aColor)
    {
        if(aSample.x < 0 || aSample.x >= mCamera.mResolution.x)
            return;

        if(aSample.y < 0 || aSample.y >= mCamera.mResolution.y)
            return;

        int x = int(aSample.x);
        int y = int(aSample.y);
        int i = 3 * (x + y * int(mCamera.mResolution.x));

        InterlockedAdd(mColor[i+0], aColor.x);
        InterlockedAdd(mColor[i+1], aColor.y);
        InterlockedAdd(mColor[i+2], aColor.z);
    }

    void kernel1D_CopyColor(float* a_out, uint a_size)
    {
        #pragma omp parallel for
        for(uint i = 0; i < a_size; i++)
            a_out[i] = mColor[i];
    }

    void kernel1D_CopyAovNormal(float* a_out, uint a_size)
    {
        #pragma omp parallel for
        for(uint i = 0; i < a_size; i++)
            a_out[i] = mAovNormal[i];
    }

    // Adds the normal at the first hit of a camera path, turned to the camera (one camera path per pixel)
    void AddAovNormal(uint aPixel, const Vec3f& aRayDir, Vec3f aNormal)
    {
        if(Dot(aNormal, aRayDir) > 0.f)
            aNormal = -aNormal;
        InterlockedAdd(mAovNormal[3*aPixel+0], aNormal.x); // atomic: on GPU threads of a subgroup may share a pixel
        InterlockedAdd(mAovNormal[3*aPixel+1], aNormal.y);
        InterlockedAdd(mAovNormal[3*aPixel+2], aNormal.z);
    }

    // Persistent threads of the GPU megakernel (kernel_slicer '-persistent 1'): there the threads of a subgroup compute
    // samples of one pixel and loop over RTVPersistent_Iters() pixels; on CPU a thread computes one sample of one pixel
    uint  RTVPersistent_ThreadId(uint a_tid) const { return a_tid; }
    uint  RTVPersistent_Iters() const { return 1; }
    void  RTVPersistent_SetIter(uint a_iter) {}
    bool  RTVPersistent_IsFirst() const { return true; }
    float RTVPersistent_ReduceAdd1f(float a_val) const { return a_val; }

    // Every path has its own random generator, which depends on the path, the iteration and the stream
    // (light and camera sub-paths of one index must be independent)
    Rng PathRng(uint aPathIdx, uint aIteration, uint aStream) const
    {
        Rng rng;
        rng.Reset(aPathIdx, (aIteration * 4 + aStream) ^ (mBaseSeed * 0x9E3779B9u));
        return rng;
    }

    int                mIterations;
    uint               mBaseSeed;
    std::vector<float> mColor;      //!< Accumulated color, 3 floats per pixel
    std::vector<float> mAovNormal;  //!< Accumulated normal at the first hit of camera paths, 3 floats per pixel
};

#endif //__RENDERER_H__
