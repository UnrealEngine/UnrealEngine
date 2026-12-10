// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Optional.h"
#include "RenderGraphResources.h"
#include "RHIGPUReadback.h"
#include "ShaderParameterMacros.h"
#include "SkinningDefinitions.h"
#include "SpanAllocator.h"
#include "Tasks/Task.h"

namespace UE::SkinningDynamicMeshBounds
{
	BEGIN_SHADER_PARAMETER_STRUCT(FShaderParameters, )
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<int4>, SkinningDynamicMeshBoundsBuffer)
		SHADER_PARAMETER(uint32, SkinningDynamicMeshBoundsMax)
	END_SHADER_PARAMETER_STRUCT()

	/** This graph's skinning dynamic mesh bounds, or empty bounds when none were written. */
	FShaderParameters GetShaderParameters(FRDGBuilder& GraphBuilder);

	/** A contiguous range of bounds slots, one per LOD of a mesh. */
	struct FRange
	{
		bool IsSet() const
		{
			return FirstSlot != INDEX_NONE;
		}

		uint32 GetSlot(int32 LODIndex) const
		{
			return IsSet() ? uint32(FirstSlot + LODIndex) : SKINNING_NO_DYNAMIC_MESH_BOUNDS;
		}

		/** The index mesh batches pass to culling for the range's first slot. */
		int32 GetMeshBoundsIndex() const
		{
			return IsSet() ? int32(SKINNING_DYNAMIC_MESH_BOUNDS_INDEX_FLAG | uint32(FirstSlot)) : INDEX_NONE;
		}

		int32 FirstSlot = INDEX_NONE;
		int32 NumSlots = 0;
	};
}

/**
 * Dynamic mesh bounds written on the GPU by skinning producers (WriteDynamicMeshBounds in SkinningDynamicMeshBounds.ush)
 * and read by instance culling and virtual shadow maps. Slots keep their bounds across frames until they are cleared.
 */
class FSkinningDynamicMeshBounds
{
public:
	static bool IsSupported();

	[[nodiscard]] UE::SkinningDynamicMeshBounds::FRange Allocate(int32 NumSlots);

	void Free(UE::SkinningDynamicMeshBounds::FRange& Range);

	void Clear(uint32 Slot)
	{
		PendingClears[Slot] = true;
	}

	uint32 GetNumSlots() const
	{
		return uint32(SlotAllocator.GetMaxSize());
	}

	[[nodiscard]] FRDGBufferRef Update(FRDGBuilder& GraphBuilder, ERDGPassFlags PassFlags, const UE::Tasks::FTask& PrerequisiteClearTask);

	[[nodiscard]] TArray<uint32> TakePendingClears();

	/** Null before the first update with slots. */
	FRDGBufferRef RegisterBuffer(FRDGBuilder& GraphBuilder) const;

#if !UE_BUILD_SHIPPING
	/** A slot's bounds copied to the CPU. */
	class FReadback
	{
	public:
		bool IsReady()
		{
			return Readback.IsReady();
		}

		TOptional<FBox3f> GetBounds();

	private:
		friend FSkinningDynamicMeshBounds;

		FRHIGPUBufferReadback Readback{ TEXT("Skinning.DynamicMeshBoundsReadback") };
	};

	/** Null before the first update with slots. */
	TUniquePtr<FReadback> ReadBack(FRDGBuilder& GraphBuilder, uint32 Slot) const;
#endif

private:
	FSpanAllocator SlotAllocator;
	TBitArray<> PendingClears;
	TRefCountPtr<FRDGPooledBuffer> Buffer;
};
