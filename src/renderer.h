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
#include "framebuffer.h"

class AbstractRenderer
{
public:

    AbstractRenderer(const Scene& aScene) : mScene(aScene)
    {
        mMinPathLength = 0;
        mMaxPathLength = 2;
        mIterations = 0;
        mFramebuffer.Setup(aScene.mCamera.mResolution);
        mAovNormal.Setup(aScene.mCamera.mResolution);
    }

    virtual ~AbstractRenderer(){}

    virtual void RunIteration(int aIteration) = 0;

    virtual void GetFramebuffer(Framebuffer& oFramebuffer)
    {
        oFramebuffer = mFramebuffer;

        if(mIterations > 0)
            oFramebuffer.Scale(1.f / mIterations);
    }

    //! Normal at the first hit of camera paths averaged over iterations
    virtual void GetAovNormal(Framebuffer& oFramebuffer)
    {
        oFramebuffer = mAovNormal;

        if(mIterations > 0)
            oFramebuffer.Scale(1.f / mIterations);
    }

    //! Whether this renderer was used at all
    bool WasUsed() const { return mIterations > 0; }

public:

    uint         mMaxPathLength;
    uint         mMinPathLength;

protected:

    // Adds the normal at the first hit of a camera path, turned to the camera
    void AddAovNormal(const Vec2f& aSample, const Vec3f& aRayDir, Vec3f aNormal)
    {
        if(Dot(aNormal, aRayDir) > 0.f)
            aNormal = -aNormal;
        mAovNormal.AddColor(aSample, aNormal);
    }

    int          mIterations;
    Framebuffer  mFramebuffer;
    Framebuffer  mAovNormal;
    const Scene& mScene;
};

#endif //__RENDERER_H__
