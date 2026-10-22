// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Optional.h"
#include "RenderGraphResources.h"
#include "RHIGPUReadback.h"
#include "ShaderParameterMacros.h"
#include "SkinningDefinitions.h"
#include "SpanAllocator.h"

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
	/** Allocates slots during a frame and collects the slots whose bounds restart empty in that frame's update. */
	class FAllocator
	{
	public:
		explicit FAllocator(FSkinningDynamicMeshBounds& InBounds)
			: Bounds(InBounds)
		{
		}

		/** New slots start empty. */
		UE::SkinningDynamicMeshBounds::FRange Allocate(int32 NumSlots);

		void Clear(uint32 Slot)
		{
			Clears.Add(Slot);
		}

		const TArray<uint32>& GetClears() const
		{
			return Clears;
		}

	private:
		friend FSkinningDynamicMeshBounds;

		FSkinningDynamicMeshBounds& Bounds;
		TArray<uint32> Clears;
	};

	static bool IsSupported();

	void Free(UE::SkinningDynamicMeshBounds::FRange& Range);

	uint32 GetNumSlots() const
	{
		return uint32(SlotAllocator.GetMaxSize());
	}

	/**
	 * Sizes the buffer for NumSlots, resets the allocator's cleared slots to empty bounds and publishes the buffer as this graph's bounds.
	 * The allocator may keep clearing slots until the pass executes. Returns the buffer to write bounds into.
	 */
	FRDGBufferRef Update(FRDGBuilder& GraphBuilder, ERDGPassFlags PassFlags, uint32 NumSlots, const FAllocator& Allocator);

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
	TRefCountPtr<FRDGPooledBuffer> Buffer;
};
