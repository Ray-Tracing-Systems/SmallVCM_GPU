// Building of the hash grid of light vertices (HashGrid::Build): clear, bounding box, counting, prefix sum, filling.
// The kernels are separate entry points; one thread per cell (clear, scan_add) or per slot of a light vertex.
#include "vertexcm.slang"

[shader("compute")]
[numthreads(256, 1, 1)]
void grid_clear(uint3 tid : SV_DispatchThreadID)
{
    if(tid.x < pc.cellCount)
        gCellEnds[tid.x] = 0;
    if(tid.x < 3)
    {
        gGridBBox[tid.x]     = OrderedUint( 1e36f);
        gGridBBox[tid.x + 3] = OrderedUint(-1e36f);
    }
}

[shader("compute")]
[numthreads(256, 1, 1)]
void grid_bbox(uint3 tid : SV_DispatchThreadID)
{
    const bool   valid = tid.x < pc.count && IsLightVertexValid(tid.x);
    const float3 pos   = valid ? gLightVertexPos[tid.x].xyz : float3(0);
    for(int k = 0; k < 3; k++)
    {
        const uint minK = WaveActiveMin(valid ? OrderedUint(pos[k]) : 0xFFFFFFFF);
        const uint maxK = WaveActiveMax(valid ? OrderedUint(pos[k]) : 0);
        if(WaveIsFirstLane())
        {
            InterlockedMin(gGridBBox[k],     minK);
            InterlockedMax(gGridBBox[k + 3], maxK);
        }
    }
}

[shader("compute")]
[numthreads(256, 1, 1)]
void grid_count(uint3 tid : SV_DispatchThreadID)
{
    if(tid.x >= pc.count || !IsLightVertexValid(tid.x))
        return;
    InterlockedAdd(gCellEnds[GetCellIndex(gLightVertexPos[tid.x].xyz, GridBBoxMin())], 1);
}

[shader("compute")]
[numthreads(256, 1, 1)]
void grid_fill(uint3 tid : SV_DispatchThreadID)
{
    if(tid.x >= pc.count || !IsLightVertexValid(tid.x))
        return;
    int target;
    InterlockedAdd(gCellEnds[GetCellIndex(gLightVertexPos[tid.x].xyz, GridBBoxMin())], 1, target);
    gIndices[target] = tid.x;
}

//////////////////////////////////////////////////////////////////////////
// Exclusive prefix sum of gCellEnds: blocks of 1024 elements (256 threads x 4), sums of blocks, adding of block offsets

static const uint SCAN_BLOCK = 1024;
groupshared int sSums[256];

// exclusive scan of 4 values per thread in a group, returns the total sum of the group
int ScanGroup(uint t, inout int v[4])
{
    const int s = v[0] + v[1] + v[2] + v[3];
    sSums[t] = s;
    GroupMemoryBarrierWithGroupSync();
    for(uint off = 1; off < 256; off *= 2)
    {
        const int x = (t >= off) ? sSums[t - off] : 0;
        GroupMemoryBarrierWithGroupSync();
        sSums[t] += x;
        GroupMemoryBarrierWithGroupSync();
    }
    int excl = sSums[t] - s;
    for(int k = 0; k < 4; k++)
    {
        const int val = v[k];
        v[k] = excl;
        excl += val;
    }
    const int total = sSums[255];
    GroupMemoryBarrierWithGroupSync();
    return total;
}

[shader("compute")]
[numthreads(256, 1, 1)]
void scan_blocks(uint3 gid : SV_GroupID, uint3 ltid : SV_GroupThreadID)
{
    const uint base = gid.x * SCAN_BLOCK + ltid.x * 4;
    int v[4];
    for(uint k = 0; k < 4; k++)
        v[k] = (base + k < pc.cellCount) ? gCellEnds[base + k] : 0;
    const int total = ScanGroup(ltid.x, v);
    for(uint k = 0; k < 4; k++)
        if(base + k < pc.cellCount)
            gCellEnds[base + k] = v[k];
    if(ltid.x == 0)
        gScanSums[gid.x] = total;
}

[shader("compute")]
[numthreads(256, 1, 1)]
void scan_sums(uint3 ltid : SV_GroupThreadID) // one group
{
    const uint blocks = (pc.cellCount + SCAN_BLOCK - 1) / SCAN_BLOCK;
    int carry = 0;
    for(uint chunk = 0; chunk < blocks; chunk += SCAN_BLOCK)
    {
        const uint base = chunk + ltid.x * 4;
        int v[4];
        for(uint k = 0; k < 4; k++)
            v[k] = (base + k < blocks) ? gScanSums[base + k] : 0;
        const int total = ScanGroup(ltid.x, v);
        for(uint k = 0; k < 4; k++)
            if(base + k < blocks)
                gScanSums[base + k] = v[k] + carry;
        carry += total;
    }
}

[shader("compute")]
[numthreads(256, 1, 1)]
void scan_add(uint3 tid : SV_DispatchThreadID)
{
    if(tid.x < pc.cellCount)
        gCellEnds[tid.x] += gScanSums[tid.x / SCAN_BLOCK];
}
