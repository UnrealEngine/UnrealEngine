// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#define SKINNING_CACHE_NUM_POSITION_BYTES				12u
#define SKINNING_CACHE_NUM_TANGENT_BYTES				8u
#define SKINNING_CACHE_NUM_VERTEX_BYTES					(SKINNING_CACHE_NUM_POSITION_BYTES + SKINNING_CACHE_NUM_TANGENT_BYTES)
#define SKINNING_CACHE_POSE_VERTEX_ALIGNMENT			8u
#define SKINNING_CACHE_MAX_NUM_POSE_BYTES				0x7FFFFFE0u
#define SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES			32u
#define SKINNING_CACHE_THREAD_GROUP_SIZE				64u

#define SKINNING_CACHE_NUM_SLOT_WRITE_WORDS				3
#define SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS			0x80000000u
#define SKINNING_CACHE_SLOT_WRITE_HOLD					0x40000000u
#define SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF		0x20000000u
#define SKINNING_CACHE_SLOT_WRITE_SLOT_MASK				0x1FFFFFFFu

#define SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK		((1u << 27) - 1u)
#define SKINNING_INSTANCE_STATE_CURRENT_POSE_HALF		(1u << 27)

#define SKINNING_CACHE_VERTEX_FACTORY_FLAG				0x4u
#define SKINNING_CACHE_VERTEX_FACTORY_POSE_SIZE_SHIFT	3

#ifdef __cplusplus
#include "HLSLTypeAliases.h"

namespace UE::HLSL
{
#endif

inline uint GetSkinningCacheNumPoseBytes(uint NumVertices)
{
	const uint NumPoseVertices = (NumVertices + SKINNING_CACHE_POSE_VERTEX_ALIGNMENT - 1u) / SKINNING_CACHE_POSE_VERTEX_ALIGNMENT * SKINNING_CACHE_POSE_VERTEX_ALIGNMENT;
	return NumPoseVertices * SKINNING_CACHE_NUM_VERTEX_BYTES;
}

inline uint GetSkinningCacheTangentsOffset(uint NumPoseBytes)
{
	return (NumPoseBytes / SKINNING_CACHE_NUM_VERTEX_BYTES) * SKINNING_CACHE_NUM_POSITION_BYTES;
}

inline uint PackSkinningCacheVertexFactoryFlags(uint NumPoseBytes)
{
	return SKINNING_CACHE_VERTEX_FACTORY_FLAG | ((NumPoseBytes / SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES) << SKINNING_CACHE_VERTEX_FACTORY_POSE_SIZE_SHIFT);
}

#ifdef __cplusplus
} // namespace UE::HLSL
#else

half4 UnpackSkinningCacheTangent(uint Packed)
{
	const int4 Signed = asint(uint4(Packed << 24, Packed << 16, Packed << 8, Packed)) >> 24;
	return half4(max(float4(Signed) * (1.0f / 127.0f), -1.0f));
}

bool UsesSkinningCache(uint VertexFactoryFlags)
{
	return (VertexFactoryFlags & SKINNING_CACHE_VERTEX_FACTORY_FLAG) != 0u;
}

uint UnpackSkinningCacheNumPoseBytes(uint VertexFactoryFlags)
{
	return (VertexFactoryFlags >> SKINNING_CACHE_VERTEX_FACTORY_POSE_SIZE_SHIFT) * SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES;
}

bool HasSkinningCacheEntry(uint State)
{
	return (State & SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK) != SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK;
}

uint GetSkinningCacheEntryAddress(uint State)
{
	return (State & SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK) * SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES;
}

uint GetSkinningCacheCurrentPoseHalf(uint State)
{
	return (State & SKINNING_INSTANCE_STATE_CURRENT_POSE_HALF) != 0u ? 1u : 0u;
}

uint GetSkinningCachePositionAddress(uint PoseAddress, uint VertexIndex)
{
	return PoseAddress + VertexIndex * SKINNING_CACHE_NUM_POSITION_BYTES;
}

uint GetSkinningCacheTangentAddress(uint PoseAddress, uint NumPoseBytes, uint VertexIndex)
{
	return PoseAddress + GetSkinningCacheTangentsOffset(NumPoseBytes) + VertexIndex * SKINNING_CACHE_NUM_TANGENT_BYTES;
}

#endif
