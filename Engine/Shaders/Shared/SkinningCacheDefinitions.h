// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#define SKINNING_CACHE_NUM_POSITION_BYTES				12u
#define SKINNING_CACHE_NUM_TANGENT_BYTES				8u
#define SKINNING_CACHE_NUM_HIGH_PRECISION_TANGENT_BYTES	16u
#define SKINNING_CACHE_POSE_VERTEX_ALIGNMENT			8u
#define SKINNING_CACHE_MAX_NUM_POSE_BYTES				0x7FFFFFE0u
#define SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES			32u
#define SKINNING_CACHE_THREAD_GROUP_SIZE				64u

#define SKINNING_CACHE_NUM_SLOT_WRITE_WORDS				8
#define SKINNING_CACHE_NO_MORPH_DELTAS					0xFFFFFFFFu
#define SKINNING_CACHE_SCENE_BONE_TRANSFORMS			0xFFFFFFFFu
#define SKINNING_CACHE_NUM_MORPH_DELTA_FLOATS			6u
#define SKINNING_CACHE_NUM_CLOTH_POSE_FLOATS			6u
#define SKINNING_CACHE_MAX_CLOTH_INFLUENCES				5u
#define SKINNING_CACHE_CLOTH_SECTION_COUNT_BITS			8u
#define SKINNING_CACHE_MAX_CLOTH_SECTIONS_PER_ENTRY		((1u << SKINNING_CACHE_CLOTH_SECTION_COUNT_BITS) - 1u)

// The storage buffers the skin pass binds: headers, slot writes, deformation inputs, output vertices and dynamic mesh bounds; the cloth permutation adds its sections.
#define SKINNING_CACHE_SKIN_NUM_STORAGE_BUFFERS			5
#define SKINNING_CACHE_CLOTH_SKIN_NUM_STORAGE_BUFFERS	6
#define SKINNING_CACHE_SLOT_WRITE_SKIN_PREVIOUS			0x80000000u
#define SKINNING_CACHE_SLOT_WRITE_HOLD					0x40000000u
#define SKINNING_CACHE_SLOT_WRITE_CURRENT_POSE_HALF		0x20000000u
#define SKINNING_CACHE_SLOT_WRITE_SLOT_MASK				0x1FFFFFFFu

#define SKINNING_INSTANCE_STATE_ENTRY_OFFSET_MASK		((1u << 27) - 1u)
#define SKINNING_INSTANCE_STATE_CURRENT_POSE_HALF		(1u << 27)

#define SKINNING_CACHE_VERTEX_FACTORY_FLAG				0x4u
#define SKINNING_CACHE_VERTEX_FACTORY_POSE_SIZE_SHIFT	3
#define SKINNING_CACHE_VERTEX_FACTORY_HIGH_PRECISION_TANGENTS	0x80000000u

#define SKINNING_CACHE_VISUALIZE_COLOR_MASK				0x00FFFFFFu
#define SKINNING_CACHE_VISUALIZE_DEFORMATION			0x01000000u
#define SKINNING_CACHE_VISUALIZE_RECOMPUTE				0x02000000u

#ifdef __cplusplus
#define SKINNING_CACHE_STATIC_ASSERT(bCondition, Message) static_assert(bCondition, Message)
#else
#define SKINNING_CACHE_STATIC_ASSERT(bCondition, Message)
#endif

#ifdef __cplusplus
#include "HLSLTypeAliases.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "Math/Vector4.h"

namespace UE::HLSL
{
#endif

struct FClothSectionHeader
{
	float4x4 ClothToLocal;
	float4x4 PreviousClothToLocal;
	float3 WorldScale;
	float BlendWeight;
	uint FirstVertex;
	uint NumVertices;
	uint MappingOffset;
	uint PoseOffset;
	uint PreviousPoseOffset;
	uint NumInfluences;
	uint bHasPose;
	uint Padding;
};
SKINNING_CACHE_STATIC_ASSERT(sizeof(FClothSectionHeader) == 176, "FClothSectionHeader must match its HLSL layout");

struct FMorphRangeHeader
{
	uint Offset;
	uint NumVertices;
	uint FirstGroup;
	uint Padding;
	float4 Scale;
	float4 InvScale;
};
SKINNING_CACHE_STATIC_ASSERT(sizeof(FMorphRangeHeader) == 48, "FMorphRangeHeader must match its HLSL layout");

struct FMorphAccumulateHeader
{
	uint RangeIndex;
	uint BatchStart;
	uint FirstGroup;
	float Weight;
};
SKINNING_CACHE_STATIC_ASSERT(sizeof(FMorphAccumulateHeader) == 16, "FMorphAccumulateHeader must match its HLSL layout");

struct FUploadScatterHeader
{
	uint DestinationOffset;
	uint SourceOffset;
	uint NumFloats;
	uint FirstGroup;
};
SKINNING_CACHE_STATIC_ASSERT(sizeof(FUploadScatterHeader) == 16, "FUploadScatterHeader must match its HLSL layout");

inline uint PackSkinningCacheClothSections(uint FirstSection, uint NumSections)
{
	return (FirstSection << SKINNING_CACHE_CLOTH_SECTION_COUNT_BITS) | NumSections;
}

inline uint GetSkinningCacheFirstClothSection(uint ClothSections)
{
	return ClothSections >> SKINNING_CACHE_CLOTH_SECTION_COUNT_BITS;
}

inline uint GetSkinningCacheNumClothSections(uint ClothSections)
{
	return ClothSections & SKINNING_CACHE_MAX_CLOTH_SECTIONS_PER_ENTRY;
}

inline uint GetSkinningCacheNumTangentBytes(bool bHasHighPrecisionTangents)
{
	return bHasHighPrecisionTangents ? SKINNING_CACHE_NUM_HIGH_PRECISION_TANGENT_BYTES : SKINNING_CACHE_NUM_TANGENT_BYTES;
}

/** Adjacency layout in 32-bit words: NumVertices + 1 offsets into the triangle lists, then each vertex's triangles in ascending order. */
inline uint GetSkinningCacheNumAdjacencyWords(uint NumVertices, uint NumTriangles)
{
	return NumVertices + 1u + 3u * NumTriangles;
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

// A macro so it accepts any buffer type with Load2/Load4, including platform-specific hit group system buffers.
#define LOAD_SKINNING_CACHE_TANGENT_WORDS(PoseBuffer, TangentAddress, bHasHighPrecisionTangents, Words) \
	{ \
		Words = 0u; \
		BRANCH \
		if (bHasHighPrecisionTangents) \
		{ \
			Words = PoseBuffer.Load4(TangentAddress); \
		} \
		else \
		{ \
			Words.xy = PoseBuffer.Load2(TangentAddress); \
		} \
	}

uint4 LoadSkinningCacheTangentWords(ByteAddressBuffer PoseBuffer, uint TangentAddress, bool bHasHighPrecisionTangents)
{
	uint4 Words;
	LOAD_SKINNING_CACHE_TANGENT_WORDS(PoseBuffer, TangentAddress, bHasHighPrecisionTangents, Words);
	return Words;
}

// Words holds 4 uints for high precision tangents and 2 otherwise.
void UnpackSkinningCacheTangents(uint4 Words, bool bHasHighPrecisionTangents, out half3 TangentX, out half4 TangentZ)
{
	TangentX = bHasHighPrecisionTangents ? UnpackSkinningCacheHighPrecisionTangent(Words.xy).xyz : UnpackSkinningCacheTangent(Words.x).xyz;
	TangentZ = bHasHighPrecisionTangents ? UnpackSkinningCacheHighPrecisionTangent(Words.zw) : UnpackSkinningCacheTangent(Words.y);
}

#define LOAD_SKINNING_CACHE_TANGENTS(PoseBuffer, TangentAddress, bHasHighPrecisionTangents, TangentX, TangentZ) \
	{ \
		uint4 TangentWords; \
		LOAD_SKINNING_CACHE_TANGENT_WORDS(PoseBuffer, TangentAddress, bHasHighPrecisionTangents, TangentWords); \
		UnpackSkinningCacheTangents(TangentWords, bHasHighPrecisionTangents, TangentX, TangentZ); \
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
