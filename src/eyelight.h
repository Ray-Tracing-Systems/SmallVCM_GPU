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

#ifndef __EYELIGHT_H__
#define __EYELIGHT_H__

#include <vector>
#include <cmath>
#include "renderer.h"
#include "rng.h"

class EyeLight : public AbstractRenderer
{
public:

    EyeLight(
        const Scene& aScene,
        int aSeed = 1234
    ) :
        AbstractRenderer(aScene, aSeed)
    {}

    virtual void RunIteration(int aIteration)
    {
        const int resX = int(mCamera.mResolution.x);
        const int resY = int(mCamera.mResolution.y);

        RenderPixelBlock(uint(resX * resY), uint(aIteration), 1);

        mIterations++;
    }

    // All pixels; is executed on GPU in the generated class
    virtual void RenderPixelBlock(uint tid, uint aIteration, uint a_passNum)
    {
        #pragma omp parallel for
        for(int pixID = 0; pixID < int(tid); pixID++)
            RenderPixel(uint(pixID), aIteration);
    }

    void RenderPixel(uint tid, uint aIteration)
    {
        kernel_RenderPixel(tid, aIteration);
    }

protected:

    void kernel_RenderPixel(uint tid, uint aIteration)
    {
        const int resX = int(mCamera.mResolution.x);
        const int pixID = int(tid);
        Rng rng = PathRng(tid, aIteration, 0);

        //////////////////////////////////////////////////////////////////////////
        // Generate ray
        const int x = pixID % resX;
        const int y = pixID / resX;

        const Vec2f sample = Vec2f(float(x), float(y)) +
            (aIteration == 1 ? Vec2f(0.5f) : rng.GetVec2f());

        Ray   ray = mCamera.GenerateRay(sample);
        Isect isect;
        isect.dist = 1e36f;

        if(Intersect(ray, isect))
        {
            float dotLN = Dot(isect.normal, -ray.dir);

            if(dotLN > 0)
                AddColor(sample, Vec3f(dotLN));
            else
                AddColor(sample, Vec3f(-dotLN, 0, 0));
        }
    }
};

#endif //__EYELIGHT_H__
