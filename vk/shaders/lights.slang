// Lights of lights.h: virtual functions became switches by the light type

Light  GetLight(int aLightIdx) { return gLights[min(aLightIdx, gGlobals[0].lightCount - 1)]; }
bool   IsFinite(Light aLight)  { return aLight.type == LIGHT_AREA || aLight.type == LIGHT_POINT || aLight.type == LIGHT_SPOT; }
bool   IsDelta(Light aLight)   { return aLight.type == LIGHT_DIRECTIONAL || aLight.type == LIGHT_POINT || aLight.type == LIGHT_SPOT; }

// pdf of uniform sampling of the cone of a spot light (solid angle)
float  ConePdfW(Light aLight)  { return INV_PI_F * 0.5f / (1.f - aLight.cosCutoff); }

// Illuminates a given point in the scene, returns radiance
float3 Illuminate(Light aLight, float3 aReceivingPosition, float2 aRndTuple, out float3 oDirectionToLight, out float oDistance,
                  out float oDirectPdfW, out float oEmissionPdfW, out float oCosAtLight)
{
    const Globals g = gGlobals[0];
    oDirectionToLight = float3(0);
    oDistance = oDirectPdfW = oEmissionPdfW = 0;
    oCosAtLight = 1.f;
    if(aLight.type == LIGHT_AREA)
    {
        const float2 uv = SampleUniformTriangle(aRndTuple);
        const float3 lightPoint = aLight.p0 + aLight.e1 * uv.x + aLight.e2 * uv.y;
        oDirectionToLight = lightPoint - aReceivingPosition;
        const float distSqr = dot(oDirectionToLight, oDirectionToLight);
        oDistance = sqrt(distSqr);
        oDirectionToLight = oDirectionToLight / oDistance;
        const float cosNormalDir = dot(aLight.frameZ, -oDirectionToLight);
        if(cosNormalDir < EPS_COSINE)
            return float3(0.f);
        oDirectPdfW   = aLight.invArea * distSqr / cosNormalDir;
        oCosAtLight   = cosNormalDir;
        oEmissionPdfW = aLight.invArea * cosNormalDir * INV_PI_F;
        return aLight.intensity;
    }
    else if(aLight.type == LIGHT_DIRECTIONAL)
    {
        oDirectionToLight = -aLight.frameZ;
        oDistance     = 1e36f;
        oDirectPdfW   = 1.f;
        oEmissionPdfW = ConcentricDiscPdfA() * g.invSceneRadiusSqr;
        return aLight.intensity;
    }
    else if(aLight.type == LIGHT_POINT)
    {
        oDirectionToLight = aLight.position - aReceivingPosition;
        const float distSqr = dot(oDirectionToLight, oDirectionToLight);
        oDirectPdfW   = distSqr;
        oDistance     = sqrt(distSqr);
        oDirectionToLight = oDirectionToLight / oDistance;
        oEmissionPdfW = UniformSpherePdfW();
        return aLight.intensity;
    }
    else if(aLight.type == LIGHT_SPOT)
    {
        oDirectionToLight = aLight.position - aReceivingPosition;
        const float distSqr = dot(oDirectionToLight, oDirectionToLight);
        oDirectPdfW   = distSqr;
        oDistance     = sqrt(distSqr);
        oDirectionToLight = oDirectionToLight / oDistance;
        oEmissionPdfW = ConePdfW(aLight);
        if(dot(-oDirectionToLight, aLight.direction) < aLight.cosCutoff)
            return float3(0.f);
        return aLight.intensity;
    }
    else // background
    {
        oDirectionToLight = SampleUniformSphereW(aRndTuple, oDirectPdfW);
        oDistance     = 1e36f;
        oEmissionPdfW = oDirectPdfW * ConcentricDiscPdfA() * g.invSceneRadiusSqr;
        return aLight.intensity;
    }
}

// Emits particle from the light, returns the energy it carries
float3 Emit(Light aLight, float2 aDirRndTuple, float2 aPosRndTuple, out float3 oPosition, out float3 oDirection,
            out float oEmissionPdfW, out float oDirectPdfA, out float oCosThetaLight)
{
    const Globals g = gGlobals[0];
    oDirectPdfA    = 1.f;
    oCosThetaLight = 1.f;
    if(aLight.type == LIGHT_AREA)
    {
        const float2 uv = SampleUniformTriangle(aPosRndTuple);
        oPosition = aLight.p0 + aLight.e1 * uv.x + aLight.e2 * uv.y;
        float3 localDirOut = SampleCosHemisphereW(aDirRndTuple, oEmissionPdfW);
        oEmissionPdfW *= aLight.invArea;
        // cannot really not emit the particle, so just bias it to the correct angle
        localDirOut.z  = max(localDirOut.z, EPS_COSINE);
        oDirection     = aLight.frameX * localDirOut.x + aLight.frameY * localDirOut.y + aLight.frameZ * localDirOut.z;
        oDirectPdfA    = aLight.invArea;
        oCosThetaLight = localDirOut.z;
        return aLight.intensity * localDirOut.z;
    }
    else if(aLight.type == LIGHT_DIRECTIONAL)
    {
        const float2 xy = SampleConcentricDisc(aPosRndTuple);
        oPosition     = g.sceneCenter + g.sceneRadius * (-aLight.frameZ + aLight.frameX * xy.x + aLight.frameY * xy.y);
        oDirection    = aLight.frameZ;
        oEmissionPdfW = ConcentricDiscPdfA() * g.invSceneRadiusSqr;
        return aLight.intensity;
    }
    else if(aLight.type == LIGHT_POINT)
    {
        oPosition  = aLight.position;
        oDirection = SampleUniformSphereW(aDirRndTuple, oEmissionPdfW);
        return aLight.intensity;
    }
    else if(aLight.type == LIGHT_SPOT)
    {
        const float cosTheta = 1.f - aDirRndTuple.x * (1.f - aLight.cosCutoff);
        const float sinTheta = sqrt(max(0.f, 1.f - cosTheta * cosTheta));
        const float phi      = 2.f * PI_F * aDirRndTuple.y;
        Frame frame;
        frame.SetFromZ(aLight.direction);
        oPosition     = aLight.position;
        oDirection    = frame.ToWorld(float3(cos(phi) * sinTheta, sin(phi) * sinTheta, cosTheta));
        oEmissionPdfW = ConePdfW(aLight);
        return aLight.intensity;
    }
    else // background
    {
        float directPdf;
        oDirection = SampleUniformSphereW(aDirRndTuple, directPdf);
        const float2 xy = SampleConcentricDisc(aPosRndTuple);
        Frame frame;
        frame.SetFromZ(oDirection);
        oPosition     = g.sceneCenter + g.sceneRadius * (-oDirection + frame.mX * xy.x + frame.mY * xy.y);
        oEmissionPdfW = directPdf * ConcentricDiscPdfA() * g.invSceneRadiusSqr;
        oDirectPdfA   = directPdf;
        return aLight.intensity;
    }
}

// Radiance for a ray randomly hitting the light
float3 GetRadiance(Light aLight, float3 aRayDirection, float3 aHitPoint, out float oDirectPdfA, out float oEmissionPdfW)
{
    oDirectPdfA = oEmissionPdfW = 0;
    if(aLight.type == LIGHT_AREA)
    {
        const float cosOutL = max(0.f, dot(aLight.frameZ, -aRayDirection));
        if(cosOutL == 0)
            return float3(0);
        oDirectPdfA   = aLight.invArea;
        oEmissionPdfW = CosHemispherePdfW(aLight.frameZ, -aRayDirection) * aLight.invArea;
        return aLight.intensity;
    }
    else if(aLight.type == LIGHT_BACKGROUND)
    {
        const float directPdf   = UniformSpherePdfW();
        const float positionPdf = ConcentricDiscPdfA() * gGlobals[0].invSceneRadiusSqr;
        oDirectPdfA   = directPdf;
        oEmissionPdfW = directPdf * positionPdf;
        return aLight.intensity;
    }
    return float3(0); // delta lights cannot be hit
}
