// Triangles of the scene: hardware ray tracing (ray queries); software traversal of a BVH is added in M3.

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
