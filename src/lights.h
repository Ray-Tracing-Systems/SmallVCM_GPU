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

#ifndef __LIGHTS_H__
#define __LIGHTS_H__

#include <vector>
#include <cmath>
#include "math.h"
#include "frame.h"
#include "utils.h"

struct SceneSphere
{
    // Center of the scene's bounding sphere
    Vec3f mSceneCenter;
    // Radius of the scene's bounding sphere
    float mSceneRadius;
    // 1.f / (mSceneRadius^2)
    float mInvSceneRadiusSqr;
};

//////////////////////////////////////////////////////////////////////////
struct AreaLight
{
    AreaLight() {}


    AreaLight(
        const Vec3f &aP0,
        const Vec3f &aP1,
        const Vec3f &aP2)
    {
        p0 = aP0;
        e1 = aP1 - aP0;
        e2 = aP2 - aP0;

        Vec3f normal = Cross(e1, e2);
        float len    = Length(normal);
        mInvArea     = 2.f / len;
        mFrame.SetFromZ(normal);
    }

    Vec3f Illuminate(
        const SceneSphere &/*aSceneSphere*/,
        const Vec3f       &aReceivingPosition,
        const Vec2f       &aRndTuple,
        Vec3f             &oDirectionToLight,
        float             &oDistance,
        float             &oDirectPdfW,
        float             *oEmissionPdfW = NULL,
        float             *oCosAtLight = NULL) const
    {
        const Vec2f uv = SampleUniformTriangle(aRndTuple);
        const Vec3f lightPoint = p0 + e1 * uv.x + e2 * uv.y;

        oDirectionToLight     = lightPoint - aReceivingPosition;
        const float distSqr   = LenSqr(oDirectionToLight);
        oDistance             = std::sqrt(distSqr);
        oDirectionToLight     = oDirectionToLight / oDistance;

        const float cosNormalDir = Dot(mFrame.Normal(), -oDirectionToLight);

        // too close to, or under, tangent
        if(cosNormalDir < EPS_COSINE)
        {
            return Vec3f(0.f);
        }

        oDirectPdfW = mInvArea * distSqr / cosNormalDir;

        if(oCosAtLight)
            *oCosAtLight = cosNormalDir;

        if(oEmissionPdfW)
            *oEmissionPdfW = mInvArea * cosNormalDir * INV_PI_F;

        return mIntensity;
    }

    Vec3f Emit(
        const SceneSphere &/*aSceneSphere*/,
        const Vec2f       &aDirRndTuple,
        const Vec2f       &aPosRndTuple,
        Vec3f             &oPosition,
        Vec3f             &oDirection,
        float             &oEmissionPdfW,
        float             *oDirectPdfA,
        float             *oCosThetaLight) const
    {
        const Vec2f uv = SampleUniformTriangle(aPosRndTuple);
        oPosition = p0 + e1 * uv.x + e2 * uv.y;

        Vec3f localDirOut = SampleCosHemisphereW(aDirRndTuple, &oEmissionPdfW);

        oEmissionPdfW *= mInvArea;

        // cannot really not emit the particle, so just bias it to the correct angle
        localDirOut.z = std::max(localDirOut.z, EPS_COSINE);
        oDirection      = mFrame.ToWorld(localDirOut);

        if(oDirectPdfA)
            *oDirectPdfA = mInvArea;

        if(oCosThetaLight)
            *oCosThetaLight = localDirOut.z;

        return mIntensity * localDirOut.z;
    }

    Vec3f GetRadiance(
        const SceneSphere &/*aSceneSphere*/,
        const Vec3f       &aRayDirection,
        const Vec3f       &aHitPoint,
        float             *oDirectPdfA = NULL,
        float             *oEmissionPdfW = NULL) const
    {
        const float cosOutL = std::max(0.f, Dot(mFrame.Normal(), -aRayDirection));

        if(cosOutL == 0)
            return Vec3f(0.f);

        if(oDirectPdfA)
            *oDirectPdfA = mInvArea;

        if(oEmissionPdfW)
        {
            *oEmissionPdfW = CosHemispherePdfW(mFrame.Normal(), -aRayDirection);
            *oEmissionPdfW *= mInvArea;
        }

        return mIntensity;
    }
    // Whether the light has a finite extent (area, point) or not (directional, env. map)
    bool IsFinite() const { return true; }

    // Whether the light has delta function (point, directional) or not (area)
    bool IsDelta() const { return false; }

public:

    Vec3f p0, e1, e2;
    Frame mFrame;
    Vec3f mIntensity;
    float mInvArea;
};

//////////////////////////////////////////////////////////////////////////
struct DirectionalLight
{
    DirectionalLight() {}

    DirectionalLight(const Vec3f& aDirection)
    {
        mFrame.SetFromZ(aDirection);
    }

    Vec3f Illuminate(
        const SceneSphere &aSceneSphere,
        const Vec3f       &/*aReceivingPosition*/,
        const Vec2f       &/*aRndTuple*/,
        Vec3f             &oDirectionToLight,
        float             &oDistance,
        float             &oDirectPdfW,
        float             *oEmissionPdfW = NULL,
        float             *oCosAtLight = NULL) const
    {
        oDirectionToLight     = -mFrame.Normal();
        oDistance             = 1e36f;
        oDirectPdfW           = 1.f;

        if(oCosAtLight)
            *oCosAtLight = 1.f;

        if(oEmissionPdfW)
            *oEmissionPdfW = ConcentricDiscPdfA() * aSceneSphere.mInvSceneRadiusSqr;

        return mIntensity;
    }

    Vec3f Emit(
        const SceneSphere &aSceneSphere,
        const Vec2f       &/*aDirRndTuple*/,
        const Vec2f       &aPosRndTuple,
        Vec3f             &oPosition,
        Vec3f             &oDirection,
        float             &oEmissionPdfW,
        float             *oDirectPdfA,
        float             *oCosThetaLight) const
    {
        const Vec2f xy = SampleConcentricDisc(aPosRndTuple);

        oPosition = aSceneSphere.mSceneCenter +
            aSceneSphere.mSceneRadius * (
            -mFrame.Normal() + mFrame.Binormal() * xy.x + mFrame.Tangent() * xy.y);

        oDirection = mFrame.Normal();
        oEmissionPdfW = ConcentricDiscPdfA() * aSceneSphere.mInvSceneRadiusSqr;

        if(oDirectPdfA)
            *oDirectPdfA = 1.f;

        // Not used for infinite or delta lights
        if(oCosThetaLight)
            *oCosThetaLight = 1.f;

        return mIntensity;
    }

    Vec3f GetRadiance(
        const SceneSphere &/*aSceneSphere*/,
        const Vec3f       &/*aRayDirection*/,
        const Vec3f       &/*aHitPoint*/,
        float             *oDirectPdfA = NULL,
        float             *oEmissionPdfW = NULL) const
    {
        return Vec3f(0.f);
    }

    // Whether the light has a finite extent (area, point) or not (directional, env. map)
    bool IsFinite() const { return false; }
    
    // Whether the light has delta function (point, directional) or not (area)
    bool IsDelta() const  { return true; }

public:

    Frame mFrame;
    Vec3f mIntensity;
};


//////////////////////////////////////////////////////////////////////////
struct PointLight
{
    PointLight() {}


    PointLight(const Vec3f& aPosition)
    {
        mPosition = aPosition;
    }

    Vec3f Illuminate(
        const SceneSphere &/*aSceneSphere*/,
        const Vec3f       &aReceivingPosition,
        const Vec2f       &aRndTuple,
        Vec3f             &oDirectionToLight,
        float             &oDistance,
        float             &oDirectPdfW,
        float             *oEmissionPdfW = NULL,
        float             *oCosAtLight = NULL) const
    {
        oDirectionToLight   = mPosition - aReceivingPosition;
        const float distSqr = LenSqr(oDirectionToLight);
        oDirectPdfW         = distSqr;
        oDistance           = std::sqrt(distSqr);
        oDirectionToLight   = oDirectionToLight / oDistance;

        if(oCosAtLight)
            *oCosAtLight = 1.f;

        if(oEmissionPdfW)
            *oEmissionPdfW = UniformSpherePdfW();

        return mIntensity;
    }

    Vec3f Emit(
        const SceneSphere &/*aSceneSphere*/,
        const Vec2f       &aDirRndTuple,
        const Vec2f       &/*aPosRndTuple*/,
        Vec3f             &oPosition,
        Vec3f             &oDirection,
        float             &oEmissionPdfW,
        float             *oDirectPdfA,
        float             *oCosThetaLight) const
    {
        oPosition  = mPosition;
        oDirection = SampleUniformSphereW(aDirRndTuple, &oEmissionPdfW);

        if(oDirectPdfA)
            *oDirectPdfA = 1.f;

        // Not used for infinite or delta lights
        if(oCosThetaLight)
            *oCosThetaLight = 1.f;

        return mIntensity;
    }

    Vec3f GetRadiance(
        const SceneSphere &/*aSceneSphere*/,
        const Vec3f       &/*aRayDirection*/,
        const Vec3f       &/*aHitPoint*/,
        float             *oDirectPdfA = NULL,
        float             *oEmissionPdfW = NULL) const
    {
        return Vec3f(0.f);
    }
    
    // Whether the light has a finite extent (area, point) or not (directional, env. map)
    bool IsFinite() const { return true; }
    
    // Whether the light has delta function (point, directional) or not (area)
    bool IsDelta() const  { return true; }

public:

    Vec3f mPosition;
    Vec3f mIntensity;
};


//////////////////////////////////////////////////////////////////////////
// Point light which emits into a cone around its axis
struct SpotLight
{
    SpotLight() {}

    SpotLight(const Vec3f& aPosition, const Vec3f& aDirection, const Vec3f& aIntensity, float aCosCutoff)
    {
        mPosition  = aPosition;
        mDirection = Normalize(aDirection);
        mIntensity = aIntensity;
        mCosCutoff = aCosCutoff;
    }

    // pdf of uniform sampling of the cone (solid angle)
    float ConePdfW() const { return INV_PI_F * 0.5f / (1.f - mCosCutoff); }

    Vec3f Illuminate(
        const SceneSphere &/*aSceneSphere*/,
        const Vec3f       &aReceivingPosition,
        const Vec2f       &aRndTuple,
        Vec3f             &oDirectionToLight,
        float             &oDistance,
        float             &oDirectPdfW,
        float             *oEmissionPdfW = NULL,
        float             *oCosAtLight = NULL) const
    {
        oDirectionToLight   = mPosition - aReceivingPosition;
        const float distSqr = LenSqr(oDirectionToLight);
        oDirectPdfW         = distSqr;
        oDistance           = std::sqrt(distSqr);
        oDirectionToLight   = oDirectionToLight / oDistance;

        if(oCosAtLight)
            *oCosAtLight = 1.f;

        if(oEmissionPdfW)
            *oEmissionPdfW = ConePdfW();

        if(Dot(-oDirectionToLight, mDirection) < mCosCutoff)
            return Vec3f(0.f);
        return mIntensity;
    }

    Vec3f Emit(
        const SceneSphere &/*aSceneSphere*/,
        const Vec2f       &aDirRndTuple,
        const Vec2f       &/*aPosRndTuple*/,
        Vec3f             &oPosition,
        Vec3f             &oDirection,
        float             &oEmissionPdfW,
        float             *oDirectPdfA,
        float             *oCosThetaLight) const
    {
        const float cosTheta = 1.f - aDirRndTuple.x * (1.f - mCosCutoff);
        const float sinTheta = std::sqrt(std::max(0.f, 1.f - cosTheta * cosTheta));
        const float phi      = 2.f * PI_F * aDirRndTuple.y;
        Frame frame;
        frame.SetFromZ(mDirection);

        oPosition     = mPosition;
        oDirection    = frame.ToWorld(Vec3f(std::cos(phi) * sinTheta, std::sin(phi) * sinTheta, cosTheta));
        oEmissionPdfW = ConePdfW();

        if(oDirectPdfA)
            *oDirectPdfA = 1.f;

        // Not used for infinite or delta lights
        if(oCosThetaLight)
            *oCosThetaLight = 1.f;

        return mIntensity;
    }

    Vec3f GetRadiance(
        const SceneSphere &/*aSceneSphere*/,
        const Vec3f       &/*aRayDirection*/,
        const Vec3f       &/*aHitPoint*/,
        float             *oDirectPdfA = NULL,
        float             *oEmissionPdfW = NULL) const
    {
        return Vec3f(0.f);
    }

public:

    Vec3f mPosition;
    Vec3f mDirection;
    Vec3f mIntensity;
    float mCosCutoff;
};


//////////////////////////////////////////////////////////////////////////
struct BackgroundLight
{
    BackgroundLight()
    {
        mBackgroundColor = Vec3f(135, 206, 250) / Vec3f(255.f);
        mScale = 1.f;
    }

    Vec3f Illuminate(
        const SceneSphere &aSceneSphere,
        const Vec3f       &aReceivingPosition,
        const Vec2f       &aRndTuple,
        Vec3f             &oDirectionToLight,
        float             &oDistance,
        float             &oDirectPdfW,
        float             *oEmissionPdfW = NULL,
        float             *oCosAtLight = NULL) const
    {
        // Replace these two lines with image sampling
        oDirectionToLight = SampleUniformSphereW(aRndTuple, &oDirectPdfW);

        //oDirectionToLight = Vec3f(0.16123600f, -0.98195398f, 0.098840252f);
        Vec3f radiance = mBackgroundColor * mScale;

        // This stays even with image sampling
        oDistance = 1e36f;
        if(oEmissionPdfW)
            *oEmissionPdfW = oDirectPdfW * ConcentricDiscPdfA() *
                aSceneSphere.mInvSceneRadiusSqr;

        if(oCosAtLight)
            *oCosAtLight = 1.f;

        return radiance;
    }

    Vec3f Emit(
        const SceneSphere &aSceneSphere,
        const Vec2f       &aDirRndTuple,
        const Vec2f       &aPosRndTuple,
        Vec3f             &oPosition,
        Vec3f             &oDirection,
        float             &oEmissionPdfW,
        float             *oDirectPdfA,
        float             *oCosThetaLight) const
    {
        float directPdf;

        // Replace these two lines with image sampling
        oDirection = SampleUniformSphereW(aDirRndTuple, &directPdf);
        //oDirection = -Vec3f(0.16123600f, -0.98195398f, 0.098840252f);
        Vec3f radiance = mBackgroundColor * mScale;

        // Stays even with image sampling
        const Vec2f xy = SampleConcentricDisc(aPosRndTuple);

        Frame frame;
        frame.SetFromZ(oDirection);
        
        oPosition = aSceneSphere.mSceneCenter + aSceneSphere.mSceneRadius * (
            -oDirection + frame.Binormal() * xy.x + frame.Tangent() * xy.y);

        //oPosition = Vec3f(-1.109054f, -2.15064538f, -1.087019148f);

        oEmissionPdfW = directPdf * ConcentricDiscPdfA() *
            aSceneSphere.mInvSceneRadiusSqr;

        // For background we lie about Pdf being in area measure
        if(oDirectPdfA)
            *oDirectPdfA = directPdf;
        
        // Not used for infinite or delta lights
        if(oCosThetaLight)
            *oCosThetaLight = 1.f;

        return radiance;
    }

    Vec3f GetRadiance(
        const SceneSphere &aSceneSphere,
        const Vec3f       &/*aRayDirection*/,
        const Vec3f       &/*aHitPoint*/,
        float             *oDirectPdfA = NULL,
        float             *oEmissionPdfW = NULL) const
    {
        // Replace this with image lookup (proper pdf and such)
        // use aRayDirection
        float directPdf = UniformSpherePdfW();
        Vec3f radiance  = mBackgroundColor * mScale;

        const float positionPdf = ConcentricDiscPdfA() *
            aSceneSphere.mInvSceneRadiusSqr;

        if(oDirectPdfA)
            *oDirectPdfA   = directPdf;

        if(oEmissionPdfW)
            *oEmissionPdfW = directPdf * positionPdf;
        
        return radiance;
    }

    // Whether the light has a finite extent (area, point) or not (directional, env. map)
    bool IsFinite() const { return false; }
    
    // Whether the light has delta function (point, directional) or not (area)
    bool IsDelta() const  { return false; }

public:

    Vec3f mBackgroundColor;
    float mScale;
};
//////////////////////////////////////////////////////////////////////////
// Light of any type. Virtual functions can not be used in shaders, so all
// light types are stored in one structure and selected with 'switch'.
enum LightType
{
    kAreaLight        = 0,
    kDirectionalLight = 1,
    kPointLight       = 2,
    kBackgroundLight  = 3,
    kSpotLight        = 4
};

struct AbstractLight
{
    AbstractLight() : mType(kAreaLight) {}
    AbstractLight(const AreaLight        &aLight) : mType(kAreaLight),        mArea(aLight)        {}
    AbstractLight(const DirectionalLight &aLight) : mType(kDirectionalLight), mDirectional(aLight) {}
    AbstractLight(const PointLight       &aLight) : mType(kPointLight),       mPoint(aLight)       {}
    AbstractLight(const BackgroundLight  &aLight) : mType(kBackgroundLight),  mBackground(aLight)  {}
    AbstractLight(const SpotLight        &aLight) : mType(kSpotLight),        mSpot(aLight)        {}

    /* \brief Illuminates a given point in the scene.
     *
     * Given a point and two random samples (e.g., for position on area lights),
     * this method returns direction from point to light, distance,
     * pdf of having chosen this direction (e.g., 1 / area).
     * Optionally also returns pdf of emitting particle in this direction,
     * and cosine from lights normal (helps with PDF of hitting the light,
     * but set to 1 for point lights).
     *
     * Returns radiance.
     */
    Vec3f Illuminate(
        const SceneSphere &aSceneSphere,
        const Vec3f       &aReceivingPosition,
        const Vec2f       &aRndTuple,
        Vec3f             &oDirectionToLight,
        float             &oDistance,
        float             &oDirectPdfW,
        float             *oEmissionPdfW = NULL,
        float             *oCosAtLight = NULL) const
    {
        switch(mType)
        {
        case kAreaLight:        return mArea.Illuminate(aSceneSphere, aReceivingPosition, aRndTuple, oDirectionToLight, oDistance, oDirectPdfW, oEmissionPdfW, oCosAtLight);
        case kDirectionalLight: return mDirectional.Illuminate(aSceneSphere, aReceivingPosition, aRndTuple, oDirectionToLight, oDistance, oDirectPdfW, oEmissionPdfW, oCosAtLight);
        case kPointLight:       return mPoint.Illuminate(aSceneSphere, aReceivingPosition, aRndTuple, oDirectionToLight, oDistance, oDirectPdfW, oEmissionPdfW, oCosAtLight);
        case kSpotLight:        return mSpot.Illuminate(aSceneSphere, aReceivingPosition, aRndTuple, oDirectionToLight, oDistance, oDirectPdfW, oEmissionPdfW, oCosAtLight);
        default:                return mBackground.Illuminate(aSceneSphere, aReceivingPosition, aRndTuple, oDirectionToLight, oDistance, oDirectPdfW, oEmissionPdfW, oCosAtLight);
        }
    }

    /* \brief Emits particle from the light.
     *
     * Given two sets of random numbers (e.g., position and direction on area light),
     * this method generates a position and direction for light particle, along
     * with the pdf.
     *
     * Can also supply pdf (w.r.t. area) of choosing this position when calling
     * Illuminate. Also provides cosine on the light (this is 1 for point lights etc.).
     *
     * Returns "energy" that particle carries
     */
    Vec3f Emit(
        const SceneSphere &aSceneSphere,
        const Vec2f       &aDirRndTuple,
        const Vec2f       &aPosRndTuple,
        Vec3f             &oPosition,
        Vec3f             &oDirection,
        float             &oEmissionPdfW,
        float             *oDirectPdfA,
        float             *oCosThetaLight) const
    {
        switch(mType)
        {
        case kAreaLight:        return mArea.Emit(aSceneSphere, aDirRndTuple, aPosRndTuple, oPosition, oDirection, oEmissionPdfW, oDirectPdfA, oCosThetaLight);
        case kDirectionalLight: return mDirectional.Emit(aSceneSphere, aDirRndTuple, aPosRndTuple, oPosition, oDirection, oEmissionPdfW, oDirectPdfA, oCosThetaLight);
        case kPointLight:       return mPoint.Emit(aSceneSphere, aDirRndTuple, aPosRndTuple, oPosition, oDirection, oEmissionPdfW, oDirectPdfA, oCosThetaLight);
        case kSpotLight:        return mSpot.Emit(aSceneSphere, aDirRndTuple, aPosRndTuple, oPosition, oDirection, oEmissionPdfW, oDirectPdfA, oCosThetaLight);
        default:                return mBackground.Emit(aSceneSphere, aDirRndTuple, aPosRndTuple, oPosition, oDirection, oEmissionPdfW, oDirectPdfA, oCosThetaLight);
        }
    }

    /* \brief Returns radiance for ray randomly hitting the light
     *
     * Given ray direction and hitpoint, it returns radiance.
     * Can also provide area pdf of sampling hitpoint in Illuminate,
     * and of emitting particle along the ray (in opposite direction).
     */
    Vec3f GetRadiance(
        const SceneSphere &aSceneSphere,
        const Vec3f       &aRayDirection,
        const Vec3f       &aHitPoint,
        float             *oDirectPdfA = NULL,
        float             *oEmissionPdfW = NULL) const
    {
        switch(mType)
        {
        case kAreaLight:        return mArea.GetRadiance(aSceneSphere, aRayDirection, aHitPoint, oDirectPdfA, oEmissionPdfW);
        case kDirectionalLight: return mDirectional.GetRadiance(aSceneSphere, aRayDirection, aHitPoint, oDirectPdfA, oEmissionPdfW);
        case kPointLight:       return mPoint.GetRadiance(aSceneSphere, aRayDirection, aHitPoint, oDirectPdfA, oEmissionPdfW);
        case kSpotLight:        return mSpot.GetRadiance(aSceneSphere, aRayDirection, aHitPoint, oDirectPdfA, oEmissionPdfW);
        default:                return mBackground.GetRadiance(aSceneSphere, aRayDirection, aHitPoint, oDirectPdfA, oEmissionPdfW);
        }
    }

    // Whether the light has a finite extent (area, point) or not (directional, env. map)
    bool IsFinite() const { return mType == kAreaLight || mType == kPointLight || mType == kSpotLight; }

    // Whether the light has delta function (point, directional) or not (area)
    bool IsDelta() const  { return mType == kDirectionalLight || mType == kPointLight || mType == kSpotLight; }

    uint             mType;
    AreaLight        mArea;
    DirectionalLight mDirectional;
    PointLight       mPoint;
    BackgroundLight  mBackground;
    SpotLight        mSpot;
};

#endif //__LIGHTS_H__
