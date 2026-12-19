// BSDF of bsdf.h. The template parameter FixIsLight became a member: BSDF is stored in light vertices.

static const uint kNONE        = 0;
static const uint kDiffuse     = 1;
static const uint kPhong       = 2;
static const uint kReflect     = 4;
static const uint kRefract     = 8;
static const uint kSpecular    = kReflect | kRefract;
static const uint kNonSpecular = kDiffuse | kPhong;

static const float EPS_PHONG = 1e-3f;

struct BSDF
{
    int    mMaterialID;       // < 0 ~ invalid
    Frame  mFrame;
    float3 mLocalDirFix;
    uint   mIsDelta;
    uint   mFixIsLight;
    float  mDiffProb;
    float  mPhongProb;
    float  mReflProb;
    float  mRefrProb;
    float  mContinuationProb;
    float  mReflectCoeff;

    bool   IsValid()          { return mMaterialID >= 0; }
    bool   IsDelta()          { return mIsDelta != 0; }
    float  ContinuationProb() { return mContinuationProb; }
    float  CosThetaFix()      { return mLocalDirFix.z; }
    float3 WorldDirFix()      { return mFrame.ToWorld(mLocalDirFix); }

    [mutating] void GetComponentProbabilities(Material aMaterial)
    {
        mReflectCoeff = FresnelDielectric(mLocalDirFix.z, aMaterial.ior);
        const float albedoDiffuse = Luminance(aMaterial.diffuse);
        const float albedoPhong   = Luminance(aMaterial.phong);
        const float albedoReflect = mReflectCoeff * Luminance(aMaterial.mirror);
        const float albedoRefract = (1.f - mReflectCoeff) * (aMaterial.ior > 0.f ? 1.f : 0.f);
        const float totalAlbedo   = albedoDiffuse + albedoPhong + albedoReflect + albedoRefract;
        if(totalAlbedo < 1e-9f)
        {
            mDiffProb = mPhongProb = mReflProb = mRefrProb = 0.f;
            mContinuationProb = 0.f;
        }
        else
        {
            mDiffProb  = albedoDiffuse / totalAlbedo;
            mPhongProb = albedoPhong   / totalAlbedo;
            mReflProb  = albedoReflect / totalAlbedo;
            mRefrProb  = albedoRefract / totalAlbedo;
            mContinuationProb = MaxComp(aMaterial.diffuse + aMaterial.phong + mReflectCoeff * aMaterial.mirror) + (1.f - mReflectCoeff);
            mContinuationProb = min(1.f, max(0.f, mContinuationProb));
        }
    }

    //////////////////////////////////////////////////////////////////////////
    // Evaluation and pdf of the components

    float3 EvaluateDiffuse(Material aMaterial, float3 aLocalDirGen, inout float oDirectPdfW, inout float oReversePdfW)
    {
        if(mDiffProb == 0)
            return float3(0);
        if(mLocalDirFix.z < EPS_COSINE || aLocalDirGen.z < EPS_COSINE)
            return float3(0);
        oDirectPdfW  += mDiffProb * max(0.f, aLocalDirGen.z * INV_PI_F);
        oReversePdfW += mDiffProb * max(0.f, mLocalDirFix.z * INV_PI_F);
        if(aMaterial.diffuseRoughness > 0.f)
            return aMaterial.diffuse * INV_PI_F * OrenNayar(aMaterial, aLocalDirGen);
        return aMaterial.diffuse * INV_PI_F;
    }

    // Oren-Nayar factor of the diffuse reflectance (qualitative model), both directions are above the surface
    float OrenNayar(Material aMaterial, float3 aLocalDirGen)
    {
        const float sigma2 = aMaterial.diffuseRoughness * aMaterial.diffuseRoughness;
        const float A      = 1.f - 0.5f * sigma2 / (sigma2 + 0.33f);
        const float B      = 0.45f * sigma2 / (sigma2 + 0.09f);
        const float cosFix = max(mLocalDirFix.z, EPS_COSINE);
        const float cosGen = max(aLocalDirGen.z, EPS_COSINE);
        const float sinFix = sqrt(max(0.f, 1.f - cosFix * cosFix));
        const float sinGen = sqrt(max(0.f, 1.f - cosGen * cosGen));
        float cosPhi = 0.f;
        if(sinFix > 1e-4f && sinGen > 1e-4f)
            cosPhi = max(0.f, (mLocalDirFix.x * aLocalDirGen.x + mLocalDirFix.y * aLocalDirGen.y) / (sinFix * sinGen));
        // alpha = max(thetaFix, thetaGen), beta = min(thetaFix, thetaGen)
        const float sinAlpha = (cosFix > cosGen) ? sinGen : sinFix;
        const float tanBeta  = (cosFix > cosGen) ? sinFix / cosFix : sinGen / cosGen;
        return A + B * cosPhi * sinAlpha * tanBeta;
    }

    float3 EvaluatePhong(Material aMaterial, float3 aLocalDirGen, inout float oDirectPdfW, inout float oReversePdfW)
    {
        if(mPhongProb == 0)
            return float3(0);
        if(mLocalDirFix.z < EPS_COSINE || aLocalDirGen.z < EPS_COSINE)
            return float3(0);
        const float3 reflLocalDirIn = ReflectLocal(mLocalDirFix);
        const float dot_R_Wi = dot(reflLocalDirIn, aLocalDirGen);
        if(dot_R_Wi <= EPS_PHONG)
            return float3(0.f);
        const float pdfW = mPhongProb * PowerCosHemispherePdfW(reflLocalDirIn, aLocalDirGen, aMaterial.phongExponent);
        oDirectPdfW  += pdfW;
        oReversePdfW += pdfW;
        const float3 rho = aMaterial.phong * (aMaterial.phongExponent + 2.f) * 0.5f * INV_PI_F;
        return rho * pow(dot_R_Wi, aMaterial.phongExponent);
    }

    void PdfDiffuse(float3 aLocalDirGen, inout float oDirectPdfW, inout float oReversePdfW)
    {
        if(mDiffProb == 0)
            return;
        oDirectPdfW  += mDiffProb * max(0.f, aLocalDirGen.z * INV_PI_F);
        oReversePdfW += mDiffProb * max(0.f, mLocalDirFix.z * INV_PI_F);
    }

    void PdfPhong(Material aMaterial, float3 aLocalDirGen, inout float oDirectPdfW, inout float oReversePdfW)
    {
        if(mPhongProb == 0)
            return;
        const float3 reflLocalDirIn = ReflectLocal(mLocalDirFix);
        const float dot_R_Wi = dot(reflLocalDirIn, aLocalDirGen);
        if(dot_R_Wi <= EPS_PHONG)
            return;
        const float pdfW = PowerCosHemispherePdfW(reflLocalDirIn, aLocalDirGen, aMaterial.phongExponent) * mPhongProb;
        oDirectPdfW  += pdfW;
        oReversePdfW += pdfW;
    }

    //////////////////////////////////////////////////////////////////////////
    // Sampling of the components

    float3 SampleDiffuse(Material aMaterial, float2 aRndTuple, out float3 oLocalDirGen, inout float oPdfW)
    {
        oLocalDirGen = float3(0);
        if(mLocalDirFix.z < EPS_COSINE)
            return float3(0);
        float unweightedPdfW;
        oLocalDirGen = SampleCosHemisphereW(aRndTuple, unweightedPdfW);
        oPdfW += unweightedPdfW * mDiffProb;
        if(aMaterial.diffuseRoughness > 0.f)
            return aMaterial.diffuse * INV_PI_F * OrenNayar(aMaterial, oLocalDirGen);
        return aMaterial.diffuse * INV_PI_F;
    }

    float3 SamplePhong(Material aMaterial, float2 aRndTuple, out float3 oLocalDirGen, inout float oPdfW)
    {
        float unused;
        oLocalDirGen = SamplePowerCosHemisphereW(aRndTuple, aMaterial.phongExponent, unused);
        // Due to numeric issues in MIS, we actually need to compute all pdfs exactly the same way all the time!!!
        const float3 reflLocalDirFixed = ReflectLocal(mLocalDirFix);
        {
            Frame frame;
            frame.SetFromZ(reflLocalDirFixed);
            oLocalDirGen = frame.ToWorld(oLocalDirGen);
        }
        const float dot_R_Wi = dot(reflLocalDirFixed, oLocalDirGen);
        if(dot_R_Wi <= EPS_PHONG)
            return float3(0.f);
        float reversePdf = 0;
        PdfPhong(aMaterial, oLocalDirGen, oPdfW, reversePdf);
        const float3 rho = aMaterial.phong * (aMaterial.phongExponent + 2.f) * 0.5f * INV_PI_F;
        return rho * pow(dot_R_Wi, aMaterial.phongExponent);
    }

    float3 SampleReflect(Material aMaterial, out float3 oLocalDirGen, inout float oPdfW)
    {
        oLocalDirGen = ReflectLocal(mLocalDirFix);
        oPdfW += mReflProb;
        // BSDF is multiplied (outside) by cosine (oLocalDirGen.z), for mirror this shouldn't be done
        return mReflectCoeff * aMaterial.mirror / abs(oLocalDirGen.z);
    }

    float3 SampleRefract(Material aMaterial, out float3 oLocalDirGen, inout float oPdfW)
    {
        oLocalDirGen = float3(0);
        if(aMaterial.ior < 0)
            return float3(0);
        float cosI = mLocalDirFix.z;
        float cosT;
        float etaIncOverEtaTrans;
        if(cosI < 0.f) // hit from inside
        {
            etaIncOverEtaTrans = aMaterial.ior;
            cosI = -cosI;
            cosT = 1.f;
        }
        else
        {
            etaIncOverEtaTrans = 1.f / aMaterial.ior;
            cosT = -1.f;
        }
        const float sinI2 = 1.f - cosI * cosI;
        const float sinT2 = Sqr(etaIncOverEtaTrans) * sinI2;
        if(sinT2 < 1.f) // no total internal reflection
        {
            cosT *= sqrt(max(0.f, 1.f - sinT2));
            oLocalDirGen = float3(-etaIncOverEtaTrans * mLocalDirFix.x, -etaIncOverEtaTrans * mLocalDirFix.y, cosT);
            oPdfW += mRefrProb;
            const float refractCoeff = 1.f - mReflectCoeff;
            // only camera paths are multiplied by this factor, and etas are swapped because radiance flows in the opposite direction
            if(mFixIsLight == 0)
                return float3(refractCoeff * Sqr(etaIncOverEtaTrans) / abs(cosT));
            else
                return float3(refractCoeff / abs(cosT));
        }
        return float3(0.f);
    }

    //////////////////////////////////////////////////////////////////////////
    // Interface of the BSDF

    float3 Evaluate(float3 aWorldDirGen, out float oCosThetaGen, out float oDirectPdfW, out float oReversePdfW)
    {
        oCosThetaGen = 0;
        oDirectPdfW  = 0;
        oReversePdfW = 0;
        const float3 localDirGen = mFrame.ToLocal(aWorldDirGen);
        if(localDirGen.z * mLocalDirFix.z < 0)
            return float3(0);
        oCosThetaGen = abs(localDirGen.z);
        const Material mat = gMaterials[mMaterialID];
        float3 result = EvaluateDiffuse(mat, localDirGen, oDirectPdfW, oReversePdfW);
        result += EvaluatePhong(mat, localDirGen, oDirectPdfW, oReversePdfW);
        return result;
    }

    float Pdf(float3 aWorldDirGen, bool aEvalRevPdf)
    {
        const float3 localDirGen = mFrame.ToLocal(aWorldDirGen);
        if(localDirGen.z * mLocalDirFix.z < 0)
            return 0;
        const Material mat = gMaterials[mMaterialID];
        float directPdfW  = 0;
        float reversePdfW = 0;
        PdfDiffuse(localDirGen, directPdfW, reversePdfW);
        PdfPhong(mat, localDirGen, directPdfW, reversePdfW);
        return aEvalRevPdf ? reversePdfW : directPdfW;
    }

    float3 Sample(float3 aRndTriplet, out float3 oWorldDirGen, out float oPdfW, out float oCosThetaGen, out uint oSampledEvent)
    {
        oWorldDirGen = float3(0);
        oCosThetaGen = 0;
        uint sampledEvent;
        if(aRndTriplet.z < mDiffProb)
            sampledEvent = kDiffuse;
        else if(aRndTriplet.z < mDiffProb + mPhongProb)
            sampledEvent = kPhong;
        else if(aRndTriplet.z < mDiffProb + mPhongProb + mReflProb)
            sampledEvent = kReflect;
        else
            sampledEvent = kRefract;
        oSampledEvent = sampledEvent;

        const Material mat = gMaterials[mMaterialID];
        oPdfW = 0;
        float  unused = 0;
        float3 result = float3(0);
        float3 localDirGen;
        if(sampledEvent == kDiffuse)
        {
            result += SampleDiffuse(mat, aRndTriplet.xy, localDirGen, oPdfW);
            if(IsZero(result))
                return float3(0);
            result += EvaluatePhong(mat, localDirGen, oPdfW, unused);
        }
        else if(sampledEvent == kPhong)
        {
            result += SamplePhong(mat, aRndTriplet.xy, localDirGen, oPdfW);
            if(IsZero(result))
                return float3(0);
            result += EvaluateDiffuse(mat, localDirGen, oPdfW, unused);
        }
        else if(sampledEvent == kReflect)
        {
            result += SampleReflect(mat, localDirGen, oPdfW);
            if(IsZero(result))
                return float3(0);
        }
        else
        {
            result += SampleRefract(mat, localDirGen, oPdfW);
            if(IsZero(result))
                return float3(0);
        }
        oCosThetaGen = abs(localDirGen.z);
        if(oCosThetaGen < EPS_COSINE)
            return float3(0.f);
        oWorldDirGen = mFrame.ToWorld(localDirGen);
        return result;
    }
};

BSDF MakeBSDF(Ray aRay, Isect aIsect, bool aFixIsLight)
{
    BSDF bsdf;
    bsdf.mMaterialID = -1;
    bsdf.mFixIsLight = aFixIsLight ? 1 : 0;
    bsdf.mIsDelta    = 0;
    bsdf.mDiffProb   = bsdf.mPhongProb = bsdf.mReflProb = bsdf.mRefrProb = 0;
    bsdf.mContinuationProb = 0;
    bsdf.mReflectCoeff     = 0;
    bsdf.mFrame.SetFromZ(aIsect.normal);
    bsdf.mLocalDirFix = bsdf.mFrame.ToLocal(-aRay.dir);
    // reject rays that are too parallel with tangent plane
    if(abs(bsdf.mLocalDirFix.z) < EPS_COSINE)
        return bsdf;
    bsdf.GetComponentProbabilities(gMaterials[aIsect.matID]);
    bsdf.mIsDelta    = (bsdf.mDiffProb == 0 && bsdf.mPhongProb == 0) ? 1 : 0;
    bsdf.mMaterialID = aIsect.matID;
    return bsdf;
}
