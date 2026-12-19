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

#ifndef __BSDF_H__
#define __BSDF_H__

#include <vector>
#include <cmath>
#include "math.h"
#include "frame.h"
#include "ray.h"
#include "materials.h"
#include "utils.h"

//////////////////////////////////////////////////////////////////////////
// BSDF, most magic happens here
//
// One of important conventions is prefixing direction with World when
// are in world coordinates and with Local when they are in local frame,
// i.e., mFrame.
//
// Another important convention if suffix Fix and Gen.
// For PDF computation, we need to know which direction is given (Fix),
// and which is the generated (Gen) direction. This is important even
// when simply evaluating BSDF.
// In BPT, we call Evaluate() when directly connecting to light/camera.
// This gives us both directions required for evaluating BSDF.
// However, for MIS we also need to know probabilities of having sampled
// this path via BSDF sampling, and we need that for both possible directions.
// The Fix/Gen convention (along with Direct and Reverse for PDF) clearly
// establishes which PDF is which.
//
// The BSDF also knows direction of tracing, whether from camera
// (aFixIsLight == false) or from light (aFixIsLight == true). This is identical to Veach's
// Adjoint BSDF (except the name is more straightforward).
// For us this is only used when refracting.
// (It was a template parameter, but template structures can not be translated to shaders.)
// The BSDF keeps a copy of its material, so it can be stored in a light vertex and evaluated without the scene.

#define EPS_PHONG 1e-3f

class BSDF
{
    struct ComponentProbabilities
    {
        float diffProb;
        float phongProb;
        float reflProb;
        float refrProb;
    };
public:
    enum Events
    {
        kNONE        = 0,
        kDiffuse     = 1,
        kPhong       = 2,
        kReflect     = 4,
        kRefract     = 8,
        kSpecular    = (kReflect  | kRefract),
        kNonSpecular = (kDiffuse  | kPhong),
        kAll         = (kSpecular | kNonSpecular)
    };

public:
    BSDF():mMaterialID(-1){};

    BSDF(
        const Ray      &aRay,
        const Isect    &aIsect,
        const Material &aMaterial,
        bool           aFixIsLight)
    {
        Setup(aRay, aIsect, aMaterial, aFixIsLight);
    }

    void Setup(
        const Ray      &aRay,
        const Isect    &aIsect,
        const Material &aMaterial,
        bool           aFixIsLight)
    {
        mMaterialID = -1;
        mMat        = aMaterial;
        mFixIsLight = aFixIsLight ? 1 : 0;
        mFrame.SetFromZ(aIsect.normal);
        mLocalDirFix = mFrame.ToLocal(-aRay.dir);

        // reject rays that are too parallel with tangent plane
        if(std::abs(mLocalDirFix.z) < EPS_COSINE)
        {
            return;
        }

        const Material &mat = mMat;
        GetComponentProbabilities(mat, mProbabilities);

        mIsDelta = ((mProbabilities.diffProb == 0) && (mProbabilities.phongProb == 0)) ? 1 : 0;

        // now it becomes valid
        mMaterialID = aIsect.matID;
    }

    /* \brief Given a direction, evaluates BSDF
     *
     * Returns value of BSDF, as well as cosine for the
     * aWorldDirGen direction.
     * Can return probability (w.r.t. solid angle W),
     * of having sampled aWorldDirGen given mLocalDirFix (oDirectPdfW),
     * and of having sampled mLocalDirFix given aWorldDirGen (oReversePdfW).
     *
     */
    Vec3f Evaluate(
        const Vec3f &aWorldDirGen,
        float       &oCosThetaGen,
        float       *oDirectPdfW = NULL,
        float       *oReversePdfW = NULL) const
    {
        Vec3f result(0.f);

        if(oDirectPdfW)  *oDirectPdfW = 0;
        if(oReversePdfW) *oReversePdfW = 0;

        const Vec3f localDirGen = mFrame.ToLocal(aWorldDirGen);

        if(localDirGen.z * mLocalDirFix.z < 0)
            return result;

        oCosThetaGen = std::abs(localDirGen.z);

        const Material &mat = mMat;

        result += EvaluateDiffuse(mat, localDirGen, oDirectPdfW, oReversePdfW);
        result += EvaluatePhong(mat, localDirGen, oDirectPdfW, oReversePdfW);

        return result;
    }

    /* \brief Given a direction, evaluates Pdf
     *
     * By default returns PDF with which would be aWorldDirGen
     * generated from mLocalDirFix. When aEvalRevPdf == true,
     * it provides PDF for the reverse direction.
     */
    float Pdf(
        const Vec3f &aWorldDirGen,
        const bool  aEvalRevPdf = false) const
    {
        const Vec3f localDirGen = mFrame.ToLocal(aWorldDirGen);

        if(localDirGen.z * mLocalDirFix.z < 0)
            return 0;

        const Material &mat = mMat;

        float directPdfW  = 0;
        float reversePdfW = 0;

        PdfDiffuse(mat, localDirGen, &directPdfW, &reversePdfW);
        PdfPhong(mat, localDirGen, &directPdfW, &reversePdfW);

        return aEvalRevPdf ? reversePdfW : directPdfW;
    }

    /* \brief Given 3 random numbers, samples new direction from BSDF.
     *
     * Uses z component of random triplet to pick BSDF component from
     * which it will sample direction. If non-specular component is chosen,
     * it will also evaluate the other (non-specular) BSDF components.
     * Return BSDF factor for given direction, as well as PDF choosing that direction.
     * Can return event which has been sampled.
     * If result is Vec3f(0,0,0), then the sample should be discarded.
     */
    Vec3f Sample(
        const Vec3f &aRndTriplet,
        Vec3f       &oWorldDirGen,
        float       &oPdfW,
        float       &oCosThetaGen,
        uint        *oSampledEvent = NULL) const
    {
        uint sampledEvent;

        if(aRndTriplet.z < mProbabilities.diffProb)
            sampledEvent = kDiffuse;
        else if(aRndTriplet.z < mProbabilities.diffProb + mProbabilities.phongProb)
            sampledEvent = kPhong;
        else if(aRndTriplet.z < mProbabilities.diffProb + mProbabilities.phongProb + mProbabilities.reflProb)
            sampledEvent = kReflect;
        else
            sampledEvent = kRefract;

        if(oSampledEvent)
            *oSampledEvent = sampledEvent;

        const Material &mat = mMat;

        oPdfW = 0;
        Vec3f result(0.f);
        Vec3f localDirGen;

        if(sampledEvent == kDiffuse)
        {
            result += SampleDiffuse(mat, GetXY(aRndTriplet), localDirGen, oPdfW);
            
            if(IsZero(result))
                return Vec3f(0.f);
            
            result += EvaluatePhong(mat, localDirGen, &oPdfW);
        }
        else if(sampledEvent == kPhong)
        {
            result += SamplePhong(mat, GetXY(aRndTriplet), localDirGen, oPdfW);
            
            if(IsZero(result))
                return Vec3f(0.f);
            
            result += EvaluateDiffuse(mat, localDirGen, &oPdfW);
        }
        else if(sampledEvent == kReflect)
        {
            result += SampleReflect(mat, GetXY(aRndTriplet), localDirGen, oPdfW);

            if(IsZero(result))
                return Vec3f(0.f);
        }
        else
        {
            result += SampleRefract(mat, GetXY(aRndTriplet), localDirGen, oPdfW);
            if(IsZero(result))
                return Vec3f(0.f);
        }

        oCosThetaGen   = std::abs(localDirGen.z);
        if(oCosThetaGen < EPS_COSINE)
            return Vec3f(0.f);

        oWorldDirGen = mFrame.ToWorld(localDirGen);
        return result;
    }


    bool  IsValid() const           { return mMaterialID >= 0;             }
    bool  IsDelta() const           { return mIsDelta != 0;                }
    float ContinuationProb() const  { return mContinuationProb;            }
    float CosThetaFix() const       { return mLocalDirFix.z;               }
    Vec3f WorldDirFix() const       { return mFrame.ToWorld(mLocalDirFix); }

private:

    ////////////////////////////////////////////////////////////////////////////
    // Sampling methods
    // All sampling methods take material, 2 random numbers [0-1[,
    // and return BSDF factor, generated direction in local coordinates, and PDF
    ////////////////////////////////////////////////////////////////////////////

    Vec3f SampleDiffuse(
        const Material &aMaterial,
        const Vec2f    &aRndTuple,
        Vec3f          &oLocalDirGen,
        float          &oPdfW) const
    {
        if(mLocalDirFix.z < EPS_COSINE)
            return Vec3f(0.f);

        float unweightedPdfW;
        oLocalDirGen = SampleCosHemisphereW(aRndTuple, &unweightedPdfW);
        oPdfW += unweightedPdfW * mProbabilities.diffProb;

        if(aMaterial.mDiffuseRoughness > 0.f)
            return aMaterial.mDiffuseReflectance * INV_PI_F * OrenNayar(aMaterial, oLocalDirGen);
        return aMaterial.mDiffuseReflectance * INV_PI_F;
    }

    // Oren-Nayar factor of the diffuse reflectance (qualitative model), both directions are above the surface
    float OrenNayar(
        const Material &aMaterial,
        const Vec3f    &aLocalDirGen) const
    {
        const float sigma2 = aMaterial.mDiffuseRoughness * aMaterial.mDiffuseRoughness;
        const float A      = 1.f - 0.5f * sigma2 / (sigma2 + 0.33f);
        const float B      = 0.45f * sigma2 / (sigma2 + 0.09f);
        const float cosFix = std::max(mLocalDirFix.z, EPS_COSINE);
        const float cosGen = std::max(aLocalDirGen.z, EPS_COSINE);
        const float sinFix = std::sqrt(std::max(0.f, 1.f - cosFix * cosFix));
        const float sinGen = std::sqrt(std::max(0.f, 1.f - cosGen * cosGen));

        float cosPhi = 0.f;
        if(sinFix > 1e-4f && sinGen > 1e-4f)
            cosPhi = std::max(0.f, (mLocalDirFix.x * aLocalDirGen.x + mLocalDirFix.y * aLocalDirGen.y) / (sinFix * sinGen));

        // alpha = max(thetaFix, thetaGen), beta = min(thetaFix, thetaGen)
        const float sinAlpha = (cosFix > cosGen) ? sinGen : sinFix;
        const float tanBeta  = (cosFix > cosGen) ? sinFix / cosFix : sinGen / cosGen;
        return A + B * cosPhi * sinAlpha * tanBeta;
    }

    Vec3f SamplePhong(
        const Material &aMaterial,
        const Vec2f    &aRndTuple,
        Vec3f          &oLocalDirGen,
        float          &oPdfW) const
    {
        oLocalDirGen = SamplePowerCosHemisphereW(aRndTuple, aMaterial.mPhongExponent, NULL);

        // Due to numeric issues in MIS, we actually need to compute all pdfs
        // exactly the same way all the time!!!
        const Vec3f reflLocalDirFixed = ReflectLocal(mLocalDirFix);
        {
            Frame frame;
            frame.SetFromZ(reflLocalDirFixed);
            oLocalDirGen = frame.ToWorld(oLocalDirGen);
        }

        const float dot_R_Wi = Dot(reflLocalDirFixed, oLocalDirGen);

        if(dot_R_Wi <= EPS_PHONG)
            return Vec3f(0.f);

        PdfPhong(aMaterial, oLocalDirGen, &oPdfW);

        const Vec3f rho = aMaterial.mPhongReflectance *
            (aMaterial.mPhongExponent + 2.f) * 0.5f * INV_PI_F;

        return rho * std::pow(dot_R_Wi, aMaterial.mPhongExponent);
    }

    Vec3f SampleReflect(
        const Material &aMaterial,
        const Vec2f    &aRndTuple,
        Vec3f          &oLocalDirGen,
        float          &oPdfW) const
    {
        oLocalDirGen = ReflectLocal(mLocalDirFix);

        oPdfW += mProbabilities.reflProb;
        // BSDF is multiplied (outside) by cosine (oLocalDirGen.z),
        // for mirror this shouldn't be done, so we pre-divide here instead
        return mReflectCoeff * aMaterial.mMirrorReflectance /
            std::abs(oLocalDirGen.z);
    }

    Vec3f SampleRefract(
        const Material &aMaterial,
        const Vec2f    &aRndTuple,
        Vec3f          &oLocalDirGen,
        float          &oPdfW) const
    {
        if(aMaterial.mIOR < 0)
            return Vec3f(0.f);

        float cosI = mLocalDirFix.z;

        float cosT;
        float etaIncOverEtaTrans;

        if(cosI < 0.f) // hit from inside
        {
            etaIncOverEtaTrans = aMaterial.mIOR;
            cosI = -cosI;
            cosT = 1.f;
        }
        else
        {
            etaIncOverEtaTrans = 1.f / aMaterial.mIOR;
            cosT = -1.f;
        }

        const float sinI2 = 1.f - cosI * cosI;
        const float sinT2 = Sqr(etaIncOverEtaTrans) * sinI2;

        if(sinT2 < 1.f) // no total internal reflection
        {
            cosT *= std::sqrt(std::max(0.f, 1.f - sinT2));

            oLocalDirGen = Vec3f(
                -etaIncOverEtaTrans * mLocalDirFix.x,
                -etaIncOverEtaTrans * mLocalDirFix.y,
                cosT);

            oPdfW += mProbabilities.refrProb;

            const float refractCoeff = 1.f - mReflectCoeff;
            // only camera paths are multiplied by this factor, and etas
            // are swapped because radiance flows in the opposite direction
            if(!mFixIsLight)
                return Vec3f(refractCoeff * Sqr(etaIncOverEtaTrans) / std::abs(cosT));
            else
                return Vec3f(refractCoeff / std::abs(cosT));
        }
        //else total internal reflection, do nothing

        oPdfW += 0.f;
        return Vec3f(0.f);
    }

    ////////////////////////////////////////////////////////////////////////////
    // Evaluation methods
    ////////////////////////////////////////////////////////////////////////////

    Vec3f EvaluateDiffuse(
        const Material &aMaterial,
        const Vec3f    &aLocalDirGen,
        float          *oDirectPdfW = NULL,
        float          *oReversePdfW = NULL) const
    {
        if(mProbabilities.diffProb == 0)
            return Vec3f(0.f);

        if(mLocalDirFix.z < EPS_COSINE || aLocalDirGen.z < EPS_COSINE)
            return Vec3f(0.f);

        if(oDirectPdfW)
            *oDirectPdfW += mProbabilities.diffProb * std::max(0.f, aLocalDirGen.z * INV_PI_F);

        if(oReversePdfW)
            *oReversePdfW += mProbabilities.diffProb * std::max(0.f, mLocalDirFix.z * INV_PI_F);

        if(aMaterial.mDiffuseRoughness > 0.f)
            return aMaterial.mDiffuseReflectance * INV_PI_F * OrenNayar(aMaterial, aLocalDirGen);
        return aMaterial.mDiffuseReflectance * INV_PI_F;
    }

    Vec3f EvaluatePhong(
        const Material &aMaterial,
        const Vec3f    &aLocalDirGen,
        float          *oDirectPdfW = NULL,
        float          *oReversePdfW = NULL) const
    {
        if(mProbabilities.phongProb == 0)
            return Vec3f(0.f);

        if(mLocalDirFix.z < EPS_COSINE || aLocalDirGen.z < EPS_COSINE)
            return Vec3f(0.f);

        // assumes this is never called when rejectShadingCos(oLocalDirGen.z) is true
        const Vec3f reflLocalDirIn = ReflectLocal(mLocalDirFix);
        const float dot_R_Wi = Dot(reflLocalDirIn, aLocalDirGen);

        if(dot_R_Wi <= EPS_PHONG)
            return Vec3f(0.f);

        if(oDirectPdfW || oReversePdfW)
        {
            // the sampling is symmetric
            const float pdfW = mProbabilities.phongProb *
                PowerCosHemispherePdfW(reflLocalDirIn, aLocalDirGen, aMaterial.mPhongExponent);

            if(oDirectPdfW)
                *oDirectPdfW  += pdfW;

            if(oReversePdfW)
                *oReversePdfW += pdfW;
        }

        const Vec3f rho = aMaterial.mPhongReflectance *
            (aMaterial.mPhongExponent + 2.f) * 0.5f * INV_PI_F;

        return rho * std::pow(dot_R_Wi, aMaterial.mPhongExponent);
    }

    ////////////////////////////////////////////////////////////////////////////
    // Pdf methods
    ////////////////////////////////////////////////////////////////////////////

    void PdfDiffuse(
        const Material &aMaterial,
        const Vec3f    &aLocalDirGen,
        float          *oDirectPdfW = NULL,
        float          *oReversePdfW = NULL) const
    {
        if(mProbabilities.diffProb == 0)
            return;

        if(oDirectPdfW)
            *oDirectPdfW  += mProbabilities.diffProb *
            std::max(0.f, aLocalDirGen.z * INV_PI_F);

        if(oReversePdfW)
            *oReversePdfW += mProbabilities.diffProb *
            std::max(0.f, mLocalDirFix.z * INV_PI_F);
    }

    void PdfPhong(
        const Material &aMaterial,
        const Vec3f    &aLocalDirGen,
        float          *oDirectPdfW = NULL,
        float          *oReversePdfW = NULL) const
    {
        if(mProbabilities.phongProb == 0)
            return;

        // assumes this is never called when rejectShadingCos(oLocalDirGen.z) is true
        const Vec3f reflLocalDirIn = ReflectLocal(mLocalDirFix);
        const float dot_R_Wi = Dot(reflLocalDirIn, aLocalDirGen);

        if(dot_R_Wi <= EPS_PHONG)
            return;

        if(oDirectPdfW || oReversePdfW)
        {
            // the sampling is symmetric
            const float pdfW = PowerCosHemispherePdfW(reflLocalDirIn, aLocalDirGen,
                aMaterial.mPhongExponent) * mProbabilities.phongProb;

            if(oDirectPdfW)
                *oDirectPdfW  += pdfW;

            if(oReversePdfW)
                *oReversePdfW += pdfW;
        }
    }

    ////////////////////////////////////////////////////////////////////////////
    // Albedo methods
    ////////////////////////////////////////////////////////////////////////////

    float AlbedoDiffuse(const Material& aMaterial) const
    {
        return Luminance(aMaterial.mDiffuseReflectance);
    }

    float AlbedoPhong(const Material& aMaterial) const
    {
        return Luminance(aMaterial.mPhongReflectance);
    }

    float AlbedoReflect(const Material& aMaterial) const
    {
        return Luminance(aMaterial.mMirrorReflectance);
    }

    float AlbedoRefract(const Material& aMaterial) const
    {
        return aMaterial.mIOR > 0.f ? 1.f : 0.f;
    }

    void GetComponentProbabilities(
        const Material         &aMaterial,
        ComponentProbabilities &oProbabilities)
    {
        mReflectCoeff = FresnelDielectric(mLocalDirFix.z, aMaterial.mIOR);

        const float albedoDiffuse = AlbedoDiffuse(aMaterial);
        const float albedoPhong   = AlbedoPhong(aMaterial);
        const float albedoReflect = mReflectCoeff         * AlbedoReflect(aMaterial);
        const float albedoRefract = (1.f - mReflectCoeff) * AlbedoRefract(aMaterial);

        const float totalAlbedo = albedoDiffuse + albedoPhong + albedoReflect + albedoRefract;

        if(totalAlbedo < 1e-9f)
        {
            oProbabilities.diffProb  = 0.f;
            oProbabilities.phongProb = 0.f;
            oProbabilities.reflProb  = 0.f;
            oProbabilities.refrProb  = 0.f;
            mContinuationProb = 0.f;
        }
        else
        {
            oProbabilities.diffProb  = albedoDiffuse / totalAlbedo;
            oProbabilities.phongProb = albedoPhong   / totalAlbedo;
            oProbabilities.reflProb  = albedoReflect / totalAlbedo;
            oProbabilities.refrProb  = albedoRefract / totalAlbedo;
            // The continuation probability is max component from reflectance.
            // That way the weight of sample will never rise.
            // Luminance is another very valid option.
            mContinuationProb =
                MaxComp(aMaterial.mDiffuseReflectance +
                aMaterial.mPhongReflectance +
                mReflectCoeff * aMaterial.mMirrorReflectance) +
                (1.f - mReflectCoeff);

            mContinuationProb = std::min(1.f, std::max(0.f, mContinuationProb));
        }
    }

private:
    int   mMaterialID;       //!< Id of scene material, < 0 ~ invalid
    Material mMat;           //!< Copy of the scene material
    uint  mFixIsLight;       //!< Tracing from light (1) or from camera (0)
    Frame mFrame;            //!< Local frame of reference
    Vec3f mLocalDirFix;      //!< Incoming (fixed) direction, in local
    uint  mIsDelta;          //!< 1 when material is purely specular (uint: same layout in C++ and GPU buffers)
    ComponentProbabilities mProbabilities; //!< Sampling probabilities
    float mContinuationProb; //!< Russian roulette probability
    float mReflectCoeff;     //!< Fresnel reflection coefficient (for glass)
};

#endif //__BSDF_H__
