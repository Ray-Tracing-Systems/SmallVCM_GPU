// Sampling routines of utils.h

float FresnelDielectric(float aCosInc, float mIOR)
{
    if(mIOR < 0)
        return 1.f;
    float etaIncOverEtaTrans;
    if(aCosInc < 0.f)
    {
        aCosInc = -aCosInc;
        etaIncOverEtaTrans = mIOR;
    }
    else
    {
        etaIncOverEtaTrans = 1.f / mIOR;
    }
    const float sinTrans2 = Sqr(etaIncOverEtaTrans) * (1.f - Sqr(aCosInc));
    const float cosTrans = sqrt(max(0.f, 1.f - sinTrans2));
    const float term1 = etaIncOverEtaTrans * cosTrans;
    const float rParallel = (aCosInc - term1) / (aCosInc + term1);
    const float term2 = etaIncOverEtaTrans * aCosInc;
    const float rPerpendicular = (term2 - cosTrans) / (term2 + cosTrans);
    return 0.5f * (Sqr(rParallel) + Sqr(rPerpendicular));
}

float3 ReflectLocal(float3 aVector) { return float3(-aVector.x, -aVector.y, aVector.z); }

float3 SamplePowerCosHemisphereW(float2 aSamples, float aPower, out float oPdfW)
{
    const float term1 = 2.f * PI_F * aSamples.x;
    const float term2 = pow(aSamples.y, 1.f / (aPower + 1.f));
    const float term3 = sqrt(1.f - term2 * term2);
    oPdfW = (aPower + 1.f) * pow(term2, aPower) * (0.5f * INV_PI_F);
    return float3(cos(term1) * term3, sin(term1) * term3, term2);
}

float PowerCosHemispherePdfW(float3 aNormal, float3 aDirection, float aPower)
{
    const float cosTheta = max(0.f, dot(aNormal, aDirection));
    return (aPower + 1.f) * pow(cosTheta, aPower) * (INV_PI_F * 0.5f);
}

float2 SampleConcentricDisc(float2 aSamples)
{
    float phi, r;
    const float a = 2 * aSamples.x - 1;
    const float b = 2 * aSamples.y - 1;
    if(a > -b)
    {
        if(a > b) { r = a; phi = (PI_F / 4.f) * (b / a); }
        else      { r = b; phi = (PI_F / 4.f) * (2.f - (a / b)); }
    }
    else
    {
        if(a < b) { r = -a; phi = (PI_F / 4.f) * (4.f + (b / a)); }
        else
        {
            r = -b;
            phi = (b != 0) ? (PI_F / 4.f) * (6.f - (a / b)) : 0;
        }
    }
    return float2(r * cos(phi), r * sin(phi));
}

float ConcentricDiscPdfA() { return INV_PI_F; }

float3 SampleCosHemisphereW(float2 aSamples, out float oPdfW)
{
    const float term1 = 2.f * PI_F * aSamples.x;
    const float term2 = sqrt(1.f - aSamples.y);
    const float3 ret = float3(cos(term1) * term2, sin(term1) * term2, sqrt(aSamples.y));
    oPdfW = ret.z * INV_PI_F;
    return ret;
}

float CosHemispherePdfW(float3 aNormal, float3 aDirection) { return max(0.f, dot(aNormal, aDirection)) * INV_PI_F; }

float2 SampleUniformTriangle(float2 aSamples)
{
    const float term = sqrt(aSamples.x);
    return float2(1.f - term, aSamples.y * term);
}

float3 SampleUniformSphereW(float2 aSamples, out float oPdfSA)
{
    const float term1 = 2.f * PI_F * aSamples.x;
    const float term2 = 2.f * sqrt(aSamples.y - aSamples.y * aSamples.y);
    oPdfSA = INV_PI_F * 0.25f;
    return float3(cos(term1) * term2, sin(term1) * term2, 1.f - 2.f * aSamples.y);
}

float UniformSpherePdfW() { return INV_PI_F * 0.25f; }

float PdfWtoA(float aPdfW, float aDist, float aCosThere) { return aPdfW * abs(aCosThere) / Sqr(aDist); }
float PdfAtoW(float aPdfA, float aDist, float aCosThere) { return aPdfA * Sqr(aDist) / abs(aCosThere); }
