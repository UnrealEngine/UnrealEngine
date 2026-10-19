// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#define SKINNING_CACHE_NUM_POSITION_BYTES				12u
#define SKINNING_CACHE_NUM_TANGENT_BYTES				8u
#define SKINNING_CACHE_NUM_HIGH_PRECISION_TANGENT_BYTES	16u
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
#define SKINNING_CACHE_VERTEX_FACTORY_HIGH_PRECISION_TANGENTS	0x80000000u

#ifdef __cplusplus
#include "HLSLTypeAliases.h"

namespace UE::HLSL
{
#endif

inline uint GetSkinningCacheNumTangentBytes(bool bHasHighPrecisionTangents)
{
	return bHasHighPrecisionTangents ? SKINNING_CACHE_NUM_HIGH_PRECISION_TANGENT_BYTES : SKINNING_CACHE_NUM_TANGENT_BYTES;
}

inline uint GetSkinningCacheNumPoseBytes(uint NumVertices, bool bHasHighPrecisionTangents)
{
	const uint NumPoseVertices = (NumVertices + SKINNING_CACHE_POSE_VERTEX_ALIGNMENT - 1u) / SKINNING_CACHE_POSE_VERTEX_ALIGNMENT * SKINNING_CACHE_POSE_VERTEX_ALIGNMENT;
	return NumPoseVertices * (SKINNING_CACHE_NUM_POSITION_BYTES + GetSkinningCacheNumTangentBytes(bHasHighPrecisionTangents));
}

inline uint GetSkinningCacheTangentsOffset(uint NumPoseBytes, bool bHasHighPrecisionTangents)
{
	// Constant divisors: dividing by a runtime vertex size is a full integer divide per vertex.
	const uint NumPoseVertices8BitTangents = NumPoseBytes / (SKINNING_CACHE_NUM_POSITION_BYTES + SKINNING_CACHE_NUM_TANGENT_BYTES);
	const uint NumPoseVertices16BitTangents = NumPoseBytes / (SKINNING_CACHE_NUM_POSITION_BYTES + SKINNING_CACHE_NUM_HIGH_PRECISION_TANGENT_BYTES);
	const uint NumPoseVertices = bHasHighPrecisionTangents ? NumPoseVertices16BitTangents : NumPoseVertices8BitTangents;
	return NumPoseVertices * SKINNING_CACHE_NUM_POSITION_BYTES;
}

inline uint PackSkinningCacheVertexFactoryFlags(uint NumPoseBytes, bool bHasHighPrecisionTangents)
{
	const uint TangentFlags = bHasHighPrecisionTangents ? SKINNING_CACHE_VERTEX_FACTORY_HIGH_PRECISION_TANGENTS : 0u;
	return SKINNING_CACHE_VERTEX_FACTORY_FLAG | TangentFlags | ((NumPoseBytes / SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES) << SKINNING_CACHE_VERTEX_FACTORY_POSE_SIZE_SHIFT);
}

inline bool HasSkinningCacheHighPrecisionTangents(uint VertexFactoryFlags)
{
	return (VertexFactoryFlags & SKINNING_CACHE_VERTEX_FACTORY_HIGH_PRECISION_TANGENTS) != 0u;
}

inline uint UnpackSkinningCacheNumPoseBytes(uint VertexFactoryFlags)
{
	return ((VertexFactoryFlags & ~SKINNING_CACHE_VERTEX_FACTORY_HIGH_PRECISION_TANGENTS) >> SKINNING_CACHE_VERTEX_FACTORY_POSE_SIZE_SHIFT) * SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES;
}

#ifdef __cplusplus
} // namespace UE::HLSL
#else

half4 UnpackSkinningCacheTangent(uint Packed)
{
	const int4 Signed = asint(uint4(Packed << 24, Packed << 16, Packed << 8, Packed)) >> 24;
	return half4(max(float4(Signed) * (1.0f / 127.0f), -1.0f));
}

half4 UnpackSkinningCacheHighPrecisionTangent(uint2 Packed)
{
	const uint4 Halves = uint4(Packed.x, Packed.x >> 16, Packed.y, Packed.y >> 16);
	const int4 Signed = asint(Halves << 16) >> 16;
	return half4(max(float4(Signed) * (1.0f / 32767.0f), -1.0f));
}

void LoadSkinningCacheTangents(ByteAddressBuffer PoseBuffer, uint TangentAddress, bool bHasHighPrecisionTangents, out half3 TangentX, out half4 TangentZ)
{
	BRANCH
	if (bHasHighPrecisionTangents)
	{
		const uint4 Words = PoseBuffer.Load4(TangentAddress);
		TangentX = UnpackSkinningCacheHighPrecisionTangent(Words.xy).xyz;
		TangentZ = UnpackSkinningCacheHighPrecisionTangent(Words.zw);
	}
	else
	{
		const uint2 Words = PoseBuffer.Load2(TangentAddress);
		TangentX = UnpackSkinningCacheTangent(Words.x).xyz;
		TangentZ = UnpackSkinningCacheTangent(Words.y);
	}
}

bool UsesSkinningCache(uint VertexFactoryFlags)
{
	return (VertexFactoryFlags & SKINNING_CACHE_VERTEX_FACTORY_FLAG) != 0u;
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

uint GetSkinningCacheTangentAddress(uint PoseAddress, uint NumPoseBytes, bool bHasHighPrecisionTangents, uint VertexIndex)
{
	return PoseAddress + GetSkinningCacheTangentsOffset(NumPoseBytes, bHasHighPrecisionTangents) + VertexIndex * GetSkinningCacheNumTangentBytes(bHasHighPrecisionTangents);
}

#endif
