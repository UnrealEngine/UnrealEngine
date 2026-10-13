// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Entry vertices: float3 position, SNORM8x4 TangentX and TangentZ (the ray tracing vertex layout). Raster entries follow them with the
// previous positions.
#define SKINNING_CACHE_VERTEX_BYTES 20
// Previous positions of raster entries: one float3 per vertex.
#define SKINNING_CACHE_PREVIOUS_POSITION_BYTES 12
#define SKINNING_CACHE_ENTRY_ALIGNMENT 16u

#define SKINNING_CACHE_THREAD_GROUP_SIZE 64u

// Skin records: (slot | flags, entry offset in uints).
#define SKINNING_CACHE_RECORD_RESET_PREVIOUS 0x80000000u
#define SKINNING_CACHE_RECORD_COPY_PREVIOUS 0x40000000u
#define SKINNING_CACHE_RECORD_SLOT_MASK 0x3FFFFFFFu

// Payload of instance LOD override state words (InstanceLODOverrideDefinitions.h) for instances drawn from the skinning cache: the offset of
// the instance's raster entry in Scene.Skinning.SkinningCacheVertexBuffer in 16 byte units; ENTRY_MASK means no entry (reference pose).
#define SKINNING_INSTANCE_STATE_ENTRY_MASK ((1u << 28) - 1u)

// Local vertex factory flags of draws reading the skinning cache (FSkinningCacheVertexFactory::SetSkinningCacheDrawLayout): the skinning cache flag
// (ELocalVertexFactoryFlags::SkinningCache) and the previous positions offset in 16 byte units from bit 3.
#define SKINNING_CACHE_VF_FLAG 0x4u
#define SKINNING_CACHE_VF_OFFSET_SHIFT 3
#define SKINNING_CACHE_VF_MAX_PREVIOUS_POSITIONS_OFFSET 0xFFFFFFF0u

#ifdef __cplusplus

inline uint32 PackSkinningCacheVertexFactoryFlags(uint32 PreviousPositionsByteOffset)
{
	check(PreviousPositionsByteOffset % SKINNING_CACHE_ENTRY_ALIGNMENT == 0);
	return SKINNING_CACHE_VF_FLAG | ((PreviousPositionsByteOffset / SKINNING_CACHE_ENTRY_ALIGNMENT) << SKINNING_CACHE_VF_OFFSET_SHIFT);
}

#else

bool UsesSkinningCache(uint VertexFactoryFlags)
{
	return (VertexFactoryFlags & SKINNING_CACHE_VF_FLAG) != 0u;
}

uint GetSkinningCachePreviousPositionsOffset(uint VertexFactoryFlags)
{
	return (VertexFactoryFlags >> SKINNING_CACHE_VF_OFFSET_SHIFT) * SKINNING_CACHE_ENTRY_ALIGNMENT;
}

bool HasSkinningCacheEntry(uint State)
{
	return (State & SKINNING_INSTANCE_STATE_ENTRY_MASK) != SKINNING_INSTANCE_STATE_ENTRY_MASK;
}

#endif
