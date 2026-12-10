// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SceneRenderingAllocator.h"
#include "SkinnedGeometryVertexFactory.h"
#include "Skinning/SkinningCacheStorage.h"

namespace UE::SkinningCache
{
	/** Byte offsets into the storage that a single mesh's draws read through its stream slots. */
	struct FPoseOffsets
	{
		uint32 Positions = 0;
		uint32 Tangents = 0;
		uint32 PreviousPositions = 0;
	};

	/** The skin pass leaves a valid previous pose in the other half of every raster entry (restarts skin both halves, holds copy). */
	FPoseOffsets GetPoseOffsets(uint32 EntryOffset, uint8 CurrentPoseHalf, uint32 NumPoseBytes, bool bHasHighPrecisionTangents);

	/** One raster LOD's slot update; without offsets its draws read the static streams. */
	struct FVertexStreamUpdate
	{
		FRHIStreamSourceSlot* Positions = nullptr;
		FRHIStreamSourceSlot* Tangents = nullptr;
		FRHIStreamSourceSlot* PreviousPositions = nullptr;
		FRHIBuffer* StaticPositions = nullptr;
		FRHIBuffer* StaticTangents = nullptr;

		FRHIUniformBuffer* MeshViewParameters = nullptr;
		FRHIShaderResourceView* StaticPositionsView = nullptr;
		FRHIShaderResourceView* StaticTangentsView = nullptr;

		TOptional<FPoseOffsets> Offsets;
		int32 LODHandle = INDEX_NONE;
		uint32 NumVertices = 0;
		bool bHasHighPrecisionTangents = false;
		bool bRequestsBindingUpdate = false;
	};

	/** The buffer and positions offset a LOD's draws read. */
	struct FStreamBinding
	{
		FRHIBuffer* PositionsBuffer = nullptr;
		uint32 PositionsOffset = ~0u;
		bool bReadsStorage = false;

		bool operator==(const FStreamBinding&) const = default;
	};

	/**
	 * Returns what an update binds, or nothing when the LOD keeps its binding.
	 * A requested update rebinds even at unchanged offsets: draws read the previous pose only in the frame it was skinned.
	 * Otherwise an unchanged binding is kept, and draws read previous = current.
	 */
	TOptional<FStreamBinding> SelectStreamBinding(const FStreamBinding& Bound, const FVertexStreamUpdate& Update, FRHIBuffer* Storage);

	/**
	 * The stream slots of single mesh raster LODs and LODs ray traced with world position offsets,
	 * on platforms whose draws read the storage as vertex streams.
	 */
	class FVertexStreamBinder
	{
	public:
		void AddLOD(int32 LODHandle, FSkinnedGeometryVertexFactory::FStreamSlots&& Slots, bool bHasHighPrecisionTangents);
		void RemoveLOD(int32 LODHandle);
#if !UE_BUILD_SHIPPING
		bool HasLOD(int32 LODHandle) const;
#endif

		/**
		 * Appends the LOD's update: the offsets of an entry holding a previous pose, else the static streams.
		 * With bBindsCurrentPoseEntry, an entry holding only its current pose binds it as both poses.
		 * No-op for unregistered LODs.
		 */
		void AddUpdate(int32 LODHandle, const FSlotEntries::FEntry& Entry, uint32 NumPoseBytes, bool bBindsCurrentPoseEntry, TArray<FVertexStreamUpdate, SceneRenderingAllocator>& OutUpdates) const;

		/** LODs removed since the last call whose bindings UpdateVertexStreams() must release. */
		TArray<int32> TakeRemovedLODs();

		/**
		 * Releases the removed LODs' bindings, then records the updates that SelectStreamBinding() rebinds;
		 * draws translated after this command list read the new offsets.
		 */
		void UpdateVertexStreams(FRHICommandList& RHICmdList, FRHIBuffer* Storage, TConstArrayView<int32> RemovedLODs, TConstArrayView<FVertexStreamUpdate> Updates, uint32 FrameNumber);

	private:
		/** Typed views of one pose half of a cache entry. */
		struct FPoseViews
		{
			FShaderResourceViewRHIRef Positions;
			FShaderResourceViewRHIRef Tangents;
			uint32 PositionsOffset = ~0u;
		};

		/** What a LOD's draws bind; only touched by UpdateVertexStreams(). */
		struct FLODBinding
		{
			FPoseViews Halves[2];
			FStreamBinding Stream;
		};

		void UpdateMeshViews(FRHICommandList& RHICmdList, const FVertexStreamUpdate& Update, FRHIBuffer* Storage, FLODBinding& Binding, uint32 FrameNumber);

		/** Per LOD handle; bindings stay valid while the storage buffer stays the same. */
		TArray<FLODBinding> Bindings;
		FRHIBuffer* ViewsStorage = nullptr;

		struct FLODStreamSlots
		{
			FSkinnedGeometryVertexFactory::FStreamSlots Slots;
			bool bHasHighPrecisionTangents = false;
		};

		TArray<FLODStreamSlots> SlotsByLOD;
		TArray<int32> PendingRemovedLODs;
	};
}
