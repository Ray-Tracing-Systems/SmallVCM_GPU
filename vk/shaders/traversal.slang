// Triangles of the scene: hardware ray tracing (ray queries) or software traversal of a BVH (USE_SW_RT)

#ifndef USE_SW_RT

[[vk::binding(6, 0)]] RaytracingAccelerationStructure gTLAS;

bool IntersectTriangles(Ray aRay, inout Isect oResult)
{
    RayDesc ray;
    ray.Origin    = aRay.org;
    ray.Direction = aRay.dir;
    ray.TMin      = aRay.tmin;
    ray.TMax      = oResult.dist;
    RayQuery<RAY_FLAG_NONE> q;
    q.TraceRayInline(gTLAS, RAY_FLAG_NONE, 0xff, ray);
    while(q.Proceed()) {}
    if(q.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
        return false;
    const Triangle tri = gTriangles[q.CommittedPrimitiveIndex()];
    oResult.dist   = q.CommittedRayT();
    oResult.matID  = tri.matID;
    oResult.normal = tri.normal;
    return true;
}

bool OccludedTriangles(Ray aRay, float aTMax)
{
    RayDesc ray;
    ray.Origin    = aRay.org;
    ray.Direction = aRay.dir;
    ray.TMin      = aRay.tmin;
    ray.TMax      = aTMax;
    RayQuery<RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
    q.TraceRayInline(gTLAS, RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH, 0xff, ray);
    while(q.Proceed()) {}
    return q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
}

#else

// BVH of the cbvh builder (format BVH2_LEFT_OFFSET): children of an inner node are leftOffset and leftOffset + 1,
// a leaf has LEAF_BIT, the number of triangles and the first of them in gBVHPrims; nodes 0 and 1 are children of the root
struct BVHNode { float3 boxMin; uint leftOffset; float3 boxMax; uint escapeIndex; };

[[vk::binding(6, 0)]] StructuredBuffer<BVHNode> gBVHNodes;
[[vk::binding(7, 0)]] StructuredBuffer<uint>    gBVHPrims;   // triangles of the leaves

static const uint LEAF_BIT   = 0x80000000;
static const uint START_MASK = 0x0FFFFFFF;
static const uint SIZE_MASK  = 0x70000000;
static const uint NO_NODE    = 0xFFFFFFFF;
static const int  STACK_SIZE = 64;

// the same test as Triangle::Intersect of the original
bool IntersectTriangle(Triangle aTri, Ray aRay, inout Isect oResult)
{
    const float3 ao = aTri.p0 - aRay.org;
    const float3 bo = aTri.p1 - aRay.org;
    const float3 co = aTri.p2 - aRay.org;
    const float v0d = dot(cross(co, bo), aRay.dir);
    const float v1d = dot(cross(bo, ao), aRay.dir);
    const float v2d = dot(cross(ao, co), aRay.dir);
    if(((v0d < 0.f) && (v1d < 0.f) && (v2d < 0.f)) || ((v0d >= 0.f) && (v1d >= 0.f) && (v2d >= 0.f)))
    {
        const float distance = dot(aTri.normal, ao) / dot(aTri.normal, aRay.dir);
        if((distance > aRay.tmin) && (distance < oResult.dist))
        {
            oResult.normal = aTri.normal;
            oResult.matID  = aTri.matID;
            oResult.dist   = distance;
            return true;
        }
    }
    return false;
}

float2 RayBox(float3 aOrg, float3 aInvDir, float3 aMin, float3 aMax)
{
    const float3 t0 = (aMin - aOrg) * aInvDir;
    const float3 t1 = (aMax - aOrg) * aInvDir;
    const float3 tn = min(t0, t1);
    const float3 tf = max(t0, t1);
    return float2(max(tn.x, max(tn.y, tn.z)), min(tf.x, min(tf.y, tf.z)));
}

float SafeInverse(float a) { return abs(a) > 1e-30f ? 1.f / a : (a >= 0.f ? 1e30f : -1e30f); }

// returns the next pair of children to visit or NO_NODE, a leaf is intersected immediately
uint VisitNode(BVHNode aNode, float2 aTm, Ray aRay, bool aAnyHit, inout Isect oResult, inout bool oHit)
{
    const bool boxHit = (aTm.x <= aTm.y) && (aTm.y >= aRay.tmin) && (aTm.x <= oResult.dist);
    if(!boxHit)
        return NO_NODE;
    if((aNode.leftOffset & LEAF_BIT) == 0)
        return aNode.leftOffset;
    const uint start = aNode.leftOffset & START_MASK;
    const uint count = (aNode.leftOffset & SIZE_MASK) >> 28;
    for(uint i = start; i < start + count && !(aAnyHit && oHit); i++)
        oHit = IntersectTriangle(gTriangles[gBVHPrims[i]], aRay, oResult) || oHit;
    return NO_NODE;
}

bool TraverseBVH(Ray aRay, bool aAnyHit, inout Isect oResult)
{
    if(gGlobals[0].triangleCount == 0)
        return false;
    const float3 invDir = float3(SafeInverse(aRay.dir.x), SafeInverse(aRay.dir.y), SafeInverse(aRay.dir.z));
    uint stack[STACK_SIZE];
    int  top      = 0;
    uint children = 0;
    bool hit      = false;
    while(true)
    {
        const BVHNode n0 = gBVHNodes[children];
        const BVHNode n1 = gBVHNodes[children + 1];
        const float2  t0 = RayBox(aRay.org, invDir, n0.boxMin, n0.boxMax);
        const float2  t1 = RayBox(aRay.org, invDir, n1.boxMin, n1.boxMax);
        uint next0 = VisitNode(n0, t0, aRay, aAnyHit, oResult, hit);
        uint next1 = VisitNode(n1, t1, aRay, aAnyHit, oResult, hit);
        if(aAnyHit && hit)
            return true;
        if(next0 != NO_NODE && next1 != NO_NODE)
        {
            if(t1.x < t0.x) { const uint tmp = next0; next0 = next1; next1 = tmp; } // the nearest child first
            stack[top++] = next1;
            children = next0;
        }
        else if(next0 != NO_NODE)
            children = next0;
        else if(next1 != NO_NODE)
            children = next1;
        else if(top > 0)
            children = stack[--top];
        else
            break;
    }
    return hit;
}

bool IntersectTriangles(Ray aRay, inout Isect oResult) { return TraverseBVH(aRay, false, oResult); }

bool OccludedTriangles(Ray aRay, float aTMax)
{
    Isect isect;
    isect.dist = aTMax;
    return TraverseBVH(aRay, true, isect);
}

#endif
