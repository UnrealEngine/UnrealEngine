// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderGPUCompositor.h"

#include "TattooBuilder/CharacterTattooBuilderPasses.h"
#include "Engine/Texture.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/RealtimeGPUProfiler.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIGlobals.h"
#include "DynamicRHI.h"
#include "TextureResource.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderTransferBuffers.h"
#include "Tools/TattooBuilder/Compositor/CharacterTattooBuilderStampBuffers.h"
#include "TattooBuilder/CharacterTattooBuilderStampPasses.h"

DEFINE_LOG_CATEGORY_STATIC(LogCharacterTattooBuilderGPU, Log, All);

DECLARE_GPU_STAT(TattooComposite);
DECLARE_GPU_STAT(TattooStamp);

namespace UE::CharacterEditTools::Tattoo::Private
{
	static TAutoConsoleVariable<int32> CVarTattooBuilderLayersPerPass(
		TEXT("CharacterEditTools.TattooBuilder.LayersPerPass"),
		0,
		TEXT("Overrides the layers per accumulate dispatch of the tattoo builder GPU compositor (1..8); 0 = the request's (config Quality.LayersPerPass)."),
		ECVF_Default);

	/**
	 * Scale from RHIGetRenderQueryResult deltas to real microseconds. The Vulkan RHI already moves timestamp results onto the
	 * CPU timeline (FPlatformTime::Cycles64 units, VulkanSubmission.cpp) and RHIGetRenderQueryResult then converts them again
	 * as GPU ticks (1e9 / timestampPeriod per second, VulkanQuery.cpp), so deltas come out scaled by
	 * GetSecondsPerCycle64() * 1e9 / timestampPeriod (1/100 on Linux with a 1 ns period). Corrected here assuming the 1 ns
	 * period of current desktop GPUs (logged by LogVulkanRHI at startup); 1 on the other RHIs.
	 * CharacterEditTools.TattooBuilder.GpuTimestampScale overrides it (> 0).
	 */
	static TAutoConsoleVariable<float> CVarTattooBuilderGpuTimestampScale(
		TEXT("CharacterEditTools.TattooBuilder.GpuTimestampScale"),
		0.0f,
		TEXT("Scale applied to the tattoo builder's GPU timestamp deltas; 0 = automatic (Vulkan: 1e9 * seconds per Cycles64)."),
		ECVF_RenderThreadSafe);

	/** Kill switch of the fused final pad + resolve (same output; one full-resolution pass and one transient pair less). */
	static TAutoConsoleVariable<int32> CVarTattooBuilderFuseResolve(
		TEXT("CharacterEditTools.TattooBuilder.FuseResolve"),
		1,
		TEXT("1 (default): the last pad gather of a surface (target coverage or skin mask) resolves straight into its targets (or, for a target without a UAV, into the transient copied into it) when they have the composite size. 0: separate gather and resolve passes."),
		ECVF_RenderThreadSafe);

	/** Kill switch of the dirty-rect recomposite. */
	static TAutoConsoleVariable<int32> CVarTattooBuilderDirtyRect(
		TEXT("CharacterEditTools.TattooBuilder.DirtyRect"),
		1,
		TEXT("1 (default): a surface without stamps whose targets hold this compositor's previous update of them recomposites only the region that changed (the changed layers' old and new rects, grown by the pads and the transfer footprint). 0: every update recomposites the whole surface."),
		ECVF_RenderThreadSafe);

	/** Dirty-rect recomposite: rect helpers, the transfer footprint grid and the per-target history of the previous update. */
	namespace DirtyRect
	{
		static FIntRect Clip(const FIntRect& InRect, int32 InResolution)
		{
			const FIntRect Out(FMath::Max(InRect.Min.X, 0), FMath::Max(InRect.Min.Y, 0), FMath::Min(InRect.Max.X, InResolution), FMath::Min(InRect.Max.Y, InResolution));
			return Out.Width() > 0 && Out.Height() > 0 ? Out : FIntRect();
		}

		static bool IsEmpty(const FIntRect& InRect)
		{
			return InRect.Width() <= 0 || InRect.Height() <= 0;
		}

		static FIntRect Union(const FIntRect& InA, const FIntRect& InB)
		{
			if (IsEmpty(InA))
			{
				return InB;
			}
			if (IsEmpty(InB))
			{
				return InA;
			}
			FIntRect Out = InA;
			Out.Union(InB);
			return Out;
		}

		static FIntRect Intersect(const FIntRect& InA, const FIntRect& InB, int32 InResolution)
		{
			return Clip(FIntRect(FMath::Max(InA.Min.X, InB.Min.X), FMath::Max(InA.Min.Y, InB.Min.Y), FMath::Min(InA.Max.X, InB.Max.X), FMath::Min(InA.Max.Y, InB.Max.Y)),
				InResolution);
		}

		static FIntRect Expand(const FIntRect& InRect, int32 InPixels, int32 InResolution)
		{
			return IsEmpty(InRect) ? FIntRect() : Clip(FIntRect(InRect.Min - FIntPoint(InPixels), InRect.Max + FIntPoint(InPixels)), InResolution);
		}

		static FBox2f ToUV(const FIntRect& InRect, int32 InResolution)
		{
			return IsEmpty(InRect) ? FBox2f(ForceInit) : FBox2f(FVector2f(InRect.Min) / static_cast<float>(InResolution), FVector2f(InRect.Max) / static_cast<float>(InResolution));
		}

		/** Pixels touched by rasterising or bilinearly sampling anything inside InBox (one pixel of margin). */
		static FIntRect ToPixels(const FBox2f& InBox, int32 InResolution)
		{
			if (!InBox.bIsValid)
			{
				return FIntRect();
			}
			return Clip(FIntRect(FMath::FloorToInt32(InBox.Min.X * InResolution) - 1, FMath::FloorToInt32(InBox.Min.Y * InResolution) - 1,
				FMath::CeilToInt32(InBox.Max.X * InResolution) + 2, FMath::CeilToInt32(InBox.Max.Y * InResolution) + 2), InResolution);
		}

		/**
		 * Coarse footprint index of a UV transfer: per source-UV cell, the union of the target-UV boxes of the triangles whose
		 * source box overlaps the cell (and the reverse). Built once per transfer buffers object.
		 */
		struct FTransferGrid
		{
			static constexpr int32 Cells = 64;
			TArray<FBox2f> SourceToTarget;
			TArray<FBox2f> TargetToSource;

			static void CellRange(const FBox2f& InBox, int32& OutX0, int32& OutY0, int32& OutX1, int32& OutY1)
			{
				OutX0 = FMath::Clamp(FMath::FloorToInt32(InBox.Min.X * Cells), 0, Cells - 1);
				OutY0 = FMath::Clamp(FMath::FloorToInt32(InBox.Min.Y * Cells), 0, Cells - 1);
				OutX1 = FMath::Clamp(FMath::FloorToInt32(InBox.Max.X * Cells), 0, Cells - 1);
				OutY1 = FMath::Clamp(FMath::FloorToInt32(InBox.Max.Y * Cells), 0, Cells - 1);
			}

			static void AddToCells(TArray<FBox2f>& InOutGrid, const FBox2f& InKey, const FBox2f& InValue)
			{
				int32 X0 = 0;
				int32 Y0 = 0;
				int32 X1 = 0;
				int32 Y1 = 0;
				CellRange(InKey, X0, Y0, X1, Y1);
				for (int32 Y = Y0; Y <= Y1; ++Y)
				{
					for (int32 X = X0; X <= X1; ++X)
					{
						InOutGrid[Y * Cells + X] += InValue;
					}
				}
			}

			void Build(const FCharacterTattooBuilderUVTransferBuffers& InBuffers)
			{
				SourceToTarget.Init(FBox2f(ForceInit), Cells * Cells);
				TargetToSource.Init(FBox2f(ForceInit), Cells * Cells);
				const int32 NumTriangles = InBuffers.GetNumTriangles();
				for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
				{
					FBox2f Target(ForceInit);
					FBox2f Source(ForceInit);
					for (int32 Corner = 0; Corner < 3; ++Corner)
					{
						const FVector4f& Point = InBuffers.Corners[Triangle * 3 + Corner];
						Target += FVector2f(Point.X, Point.Y);
						Source += FVector2f(Point.Z, Point.W);
					}
					AddToCells(SourceToTarget, Source, Target);
					AddToCells(TargetToSource, Target, Source);
				}
			}

			static FBox2f Query(const TArray<FBox2f>& InGrid, const FBox2f& InBox)
			{
				FBox2f Out(ForceInit);
				if (!InBox.bIsValid)
				{
					return Out;
				}
				int32 X0 = 0;
				int32 Y0 = 0;
				int32 X1 = 0;
				int32 Y1 = 0;
				CellRange(InBox, X0, Y0, X1, Y1);
				for (int32 Y = Y0; Y <= Y1; ++Y)
				{
					for (int32 X = X0; X <= X1; ++X)
					{
						const FBox2f& Cell = InGrid[Y * Cells + X];
						if (Cell.bIsValid)
						{
							Out += Cell;
						}
					}
				}
				return Out;
			}
		};

		/** What a UV layer contributed in the previous update of a surface (index = stack position). */
		struct FLayerSignature
		{
			FVector2f Center = FVector2f::ZeroVector;
			FVector2f Size = FVector2f::ZeroVector;
			float Angle = 0.0f;
			float Opacity = 0.0f;
			/**
			 * Resource and RHI identity detect replacements; the captured texture revision also detects content changes that keep the
			 * same RHI allocation. The revision is captured from the UTexture while preparing the game-thread payload.
			 */
			const FTextureResource* Resource = nullptr;
			TRefCountPtr<FRHITexture> Artwork;
			FGuid ArtworkRevision;
			FIntRect Rect;

			bool operator==(const FLayerSignature& InOther) const
			{
				return Center == InOther.Center && Size == InOther.Size && Angle == InOther.Angle && Opacity == InOther.Opacity && Resource == InOther.Resource
					&& Artwork.GetReference() == InOther.Artwork.GetReference() && ArtworkRevision == InOther.ArtworkRevision && Rect == InOther.Rect;
			}
		};

		/** The previous update of one pair of targets by this compositor. */
		struct FSurfaceHistory
		{
			/** Hold the targets so their addresses can't be reused by other textures while the history exists. */
			TRefCountPtr<FRHITexture> Color;
			TRefCountPtr<FRHITexture> Alpha;
			/** FCharacterTattooBuilderSurfaceRequest::TargetGeneration: another value means the targets were written by someone else. */
			uint64 TargetGeneration = 0;
			int32 Resolution = 0;
			TWeakPtr<const FCharacterTattooBuilderUVTransferBuffers> Transfer;
			int32 Gutter = 0;
			TWeakPtr<const FCharacterTattooBuilderSkinMaskGeometry> Mask;
			int32 MaskGutter = 0;
			TArray<FLayerSignature> Layers;
			uint64 LastUse = 0;
		};
	}

	static double GetTimestampScale()
	{
		const float Override = CVarTattooBuilderGpuTimestampScale.GetValueOnRenderThread();
		if (Override > 0.0f)
		{
			return Override;
		}
		return RHIGetInterfaceType() == ERHIInterfaceType::Vulkan ? 1.0e9 * FPlatformTime::GetSecondsPerCycle64() : 1.0;
	}

	enum class EGPUStage : uint8
	{
		Composite,
		CoverageBuild,
		Pad,
		Transfer,
		Resolve,
		Stamp,
		StampDepth,
		Merge,
		Mask,
	};

	/** The resource and content revision are captured on the game thread; its TextureRHI is read on the render thread. */
	static FRHITexture* GetArtworkRHI(const FTextureResource* InResource)
	{
		FRHITexture* Texture = InResource ? InResource->TextureRHI.GetReference() : nullptr;
		return Texture && Texture->GetDesc().Dimension == ETextureDimension::Texture2D ? Texture : nullptr;
	}

	struct FGPULayerPayload
	{
		UE::CharacterEditTools::Shaders::FTattooLayerPassParams Params;
		FTextureResource* Resource = nullptr;
		FGuid ArtworkRevision;
		FIntRect Rect;
	};

	struct FGPUStampPayload
	{
		FTextureResource* Resource = nullptr;
		float Opacity = 1.0f;
		float MinFacing = 0.25f;
		TSharedPtr<const FCharacterTattooBuilderStampPatch> Patch;
		TOptional<FCharacterTattooBuilderStampProjector> Projector;
		TSharedPtr<const TArray<int32>> ConnectedTriangles;
		TSharedPtr<const FCharacterTattooBuilderStampOccluders> Occluders;
		TSharedPtr<const FCharacterTattooBuilderStampSurfaceGeometry> Geometry;
	};

	struct FGPUSurfacePayload
	{
		FName Surface;
		int32 Resolution = 0;
		TArray<FGPULayerPayload> Layers;
		TArray<FGPUStampPayload> Stamps;
		/** Stack order over Layers / Stamps. */
		TArray<UE::CharacterEditTools::Tattoo::Stamps::FContribution> Order;
		TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Transfer;
		int32 GutterPixels = 0;
		TSharedPtr<const FCharacterTattooBuilderSkinMaskGeometry> SkinMask;
		int32 MaskGutterPixels = 0;
		FTextureRenderTargetResource* Color = nullptr;
		FTextureRenderTargetResource* Alpha = nullptr;
		/** FCharacterTattooBuilderSurfaceRequest::TargetGeneration. */
		uint64 TargetGeneration = 0;
	};

	struct FGPURequestPayload
	{
		TArray<FGPUSurfacePayload> Surfaces;
		int32 LayersPerPass = UE::CharacterEditTools::Shaders::MaxTattooLayersPerPass;
		int32 StampDepthResolution = 1024;
		float StampDepthBias = 0.002f;
		bool bStageTimings = false;
		/** FCharacterTattooBuilderCompositeRequest::bCacheCoverage / bKeepTargetHistory. */
		bool bCacheCoverage = true;
		bool bKeepTargetHistory = true;
		FCompositorCompletions::FItem Item;
	};

	/**
	 * Render-thread buffers uploaded from immutable game-thread objects (stamp patches, occluders, connected triangle lists,
	 * surface geometry), keyed by the object and alive while it is (weak owner), bounded by an LRU of MaxEntries.
	 */
	template <typename OwnerType>
	struct TOwnedBufferCache
	{
		struct FEntry
		{
			TWeakPtr<const OwnerType> Owner;
			TRefCountPtr<FRDGPooledBuffer> Buffer;
			uint64 LastUse = 0;
		};
		TMap<const OwnerType*, FEntry> Entries;
		/** Buffers created (uploaded) by misses, and their bytes (FCacheStats::BufferUploads, tests). */
		uint64 Uploads = 0;
		uint64 UploadBytes = 0;

		template <typename CreateType>
		FRDGBufferRef FindOrCreate(FRDGBuilder& GraphBuilder, const TSharedPtr<const OwnerType>& InOwner, uint64 InUse, CreateType&& InCreate)
		{
			FEntry& Entry = Entries.FindOrAdd(InOwner.Get());
			Entry.LastUse = InUse;
			if (Entry.Buffer && Entry.Owner.Pin() == InOwner)
			{
				return GraphBuilder.RegisterExternalBuffer(Entry.Buffer);
			}
			const FRDGBufferRef Buffer = InCreate();
			++Uploads;
			UploadBytes += Buffer->Desc.GetSize();
			Entry.Owner = InOwner;
			Entry.Buffer = GraphBuilder.ConvertToExternalBuffer(Buffer);
			return Buffer;
		}

		void Prune(int32 InMaxEntries)
		{
			for (auto It = Entries.CreateIterator(); It; ++It)
			{
				if (!It.Value().Owner.IsValid())
				{
					It.RemoveCurrent();
				}
			}
			while (Entries.Num() > InMaxEntries)
			{
				const OwnerType* Oldest = nullptr;
				uint64 OldestUse = MAX_uint64;
				for (const TPair<const OwnerType*, FEntry>& Pair : Entries)
				{
					if (Pair.Value.LastUse < OldestUse)
					{
						OldestUse = Pair.Value.LastUse;
						Oldest = Pair.Key;
					}
				}
				Entries.Remove(Oldest);
			}
		}

		void Reset()
		{
			Entries.Reset();
		}
	};

	/** Per-graph identity of a "GPU"-mode depth map. */
	struct FDepthKey
	{
		const void* Occluders = nullptr;
		uint32 ProjectorHash = 0;

		bool operator==(const FDepthKey& InOther) const
		{
			return Occluders == InOther.Occluders && ProjectorHash == InOther.ProjectorHash;
		}
		friend uint32 GetTypeHash(const FDepthKey& InKey)
		{
			return HashCombine(::GetTypeHash(InKey.Occluders), InKey.ProjectorHash);
		}
	};

	/** LRU bound of the stamp buffer caches (the projection cache's default entry bound). */
	static constexpr int32 MaxStampBufferEntries = 64;
	/** At most this many resolutions of coverage maps per transfer/mask object, and none unused for MaxCoverageIdleSubmits. */
	static constexpr int32 MaxCachedResolutions = 2;
	static constexpr uint64 MaxCoverageIdleSubmits = 16;
	/** Dirty-rect histories unused for this many submits are dropped. */
	static constexpr uint64 MaxHistoryIdleSubmits = 64;
	/** A compositor without submits for this long drops the caches the last submit did not use (FCharacterTattooBuilderGPUCompositor::Tick). */
	static constexpr double IdlePruneSeconds = 5.0;

	/** Render-thread state of one GPU compositor: caches, pending completions and spare timestamp queries. */
	struct FGPUCompositorRenderState
	{
		struct FCoverageKey
		{
			/** Transfer buffers or skin mask geometry. */
			const void* Buffers = nullptr;
			int32 Resolution = 0;
			int32 Gutter = 0;
			bool bSource = false;

			bool operator==(const FCoverageKey& InOther) const
			{
				return Buffers == InOther.Buffers && Resolution == InOther.Resolution && Gutter == InOther.Gutter && bSource == InOther.bSource;
			}
			friend uint32 GetTypeHash(const FCoverageKey& InKey)
			{
				return HashCombine(HashCombine(::GetTypeHash(InKey.Buffers), ::GetTypeHash(InKey.Resolution)),
					HashCombine(::GetTypeHash(InKey.Gutter), ::GetTypeHash(InKey.bSource)));
			}
		};

		struct FCoverageEntry
		{
			TWeakPtr<const FCharacterTattooBuilderUVTransferBuffers> Buffers;
			TWeakPtr<const FCharacterTattooBuilderSkinMaskGeometry> Mask;
			TRefCountPtr<IPooledRenderTarget> Ids;
			uint64 LastUse = 0;

			bool IsAlive() const
			{
				return Buffers.IsValid() || Mask.IsValid();
			}
		};

		struct FCornerEntry
		{
			TWeakPtr<const FCharacterTattooBuilderUVTransferBuffers> Buffers;
			TRefCountPtr<FRDGPooledBuffer> Corners;
		};

		struct FPending
		{
			FCompositorCompletions::FItem Item;
			FGPUFenceRHIRef Fence;
			FRenderQueryRHIRef BeginQuery;
			FRenderQueryRHIRef EndQuery;
			/** Stage marks in graph order; each stage lasts from the previous mark (or BeginQuery) to its own. */
			TArray<TPair<EGPUStage, FRenderQueryRHIRef>> Marks;
		};

		explicit FGPUCompositorRenderState(const TSharedRef<FCompositorCompletions>& InCompletions)
			: Completions(InCompletions)
		{
		}

		void EnqueueCompletion(FCompositorCompletions::FItem&& InItem)
		{
			FPending Entry;
			Entry.Item = MoveTemp(InItem);
			Pending.Add(MoveTemp(Entry));
			NumPending.store(Pending.Num());
		}

		FRenderQueryRHIRef AllocateQuery()
		{
			if (!GSupportsTimestampRenderQueries)
			{
				return nullptr;
			}
			if (!FreeQueries.IsEmpty())
			{
				return FreeQueries.Pop(EAllowShrinking::No);
			}
			return RHICreateRenderQuery(RQT_AbsoluteTime);
		}

		void ReleaseQuery(FRenderQueryRHIRef& InQuery)
		{
			if (InQuery)
			{
				FreeQueries.Add(MoveTemp(InQuery));
			}
		}

		void AddTimestamp(FRDGBuilder& GraphBuilder, FPending& InPending, EGPUStage InStage)
		{
			FRenderQueryRHIRef Query = AllocateQuery();
			if (!Query)
			{
				return;
			}
			FRHIRenderQuery* QueryRHI = Query.GetReference();
			GraphBuilder.AddPass(RDG_EVENT_NAME("TattooTimestamp"), ERDGPassFlags::NeverCull, [QueryRHI](FRHICommandListImmediate& RHICmdList)
			{
				RHICmdList.EndRenderQuery(QueryRHI);
			});
			InPending.Marks.Emplace(InStage, MoveTemp(Query));
		}

		void PruneCaches()
		{
			// Prunes dead objects, coverage maps idle for MaxCoverageIdleSubmits submits, and more than MaxCachedResolutions per object.
			TMap<const void*, TArray<TPair<int32, uint64>>> Resolutions;
			for (auto It = Coverage.CreateIterator(); It; ++It)
			{
				if (!It.Value().IsAlive() || SubmitCounter - It.Value().LastUse > MaxCoverageIdleSubmits)
				{
					It.RemoveCurrent();
					continue;
				}
				TArray<TPair<int32, uint64>>& Entries = Resolutions.FindOrAdd(It.Key().Buffers);
				TPair<int32, uint64>* Found = Entries.FindByPredicate([&It](const TPair<int32, uint64>& InEntry) { return InEntry.Key == It.Key().Resolution; });
				if (Found)
				{
					Found->Value = FMath::Max(Found->Value, It.Value().LastUse);
				}
				else
				{
					Entries.Emplace(It.Key().Resolution, It.Value().LastUse);
				}
			}
			for (TPair<const void*, TArray<TPair<int32, uint64>>>& Pair : Resolutions)
			{
				if (Pair.Value.Num() <= MaxCachedResolutions)
				{
					continue;
				}
				Pair.Value.Sort([](const TPair<int32, uint64>& InA, const TPair<int32, uint64>& InB) { return InA.Value > InB.Value; });
				for (int32 Index = MaxCachedResolutions; Index < Pair.Value.Num(); ++Index)
				{
					const int32 Drop = Pair.Value[Index].Key;
					for (auto It = Coverage.CreateIterator(); It; ++It)
					{
						if (It.Key().Buffers == Pair.Key && It.Key().Resolution == Drop)
						{
							It.RemoveCurrent();
						}
					}
				}
			}
			for (auto It = CornerBuffers.CreateIterator(); It; ++It)
			{
				if (!It.Value().Buffers.IsValid())
				{
					It.RemoveCurrent();
				}
			}
			for (auto It = Histories.CreateIterator(); It; ++It)
			{
				// Idle, or the history holds the last reference to the target (its owner released it).
				if (SubmitCounter - It.Value().LastUse > MaxHistoryIdleSubmits || It.Value().Color->GetRefCount() <= 1)
				{
					It.RemoveCurrent();
				}
			}
			for (auto It = TransferGrids.CreateIterator(); It; ++It)
			{
				if (!It.Value().Buffers.IsValid())
				{
					It.RemoveCurrent();
				}
			}
			PatchBuffers.Prune(MaxStampBufferEntries);
			OccluderBuffers.Prune(MaxStampBufferEntries);
			TriangleListBuffers.Prune(MaxStampBufferEntries);
			GeometryVertexBuffers.Prune(MaxStampBufferEntries);
			GeometryIndexBuffers.Prune(MaxStampBufferEntries);
		}

		/** Idle compositor: drops the coverage maps the last submit did not use, then prunes as usual. */
		void PruneIdle()
		{
			for (auto It = Coverage.CreateIterator(); It; ++It)
			{
				if (It.Value().LastUse < SubmitCounter)
				{
					It.RemoveCurrent();
				}
			}
			PruneCaches();
		}

		void ResetAllCaches()
		{
			Coverage.Reset();
			CornerBuffers.Reset();
			Histories.Reset();
			TransferGrids.Reset();
			PatchBuffers.Reset();
			OccluderBuffers.Reset();
			TriangleListBuffers.Reset();
			GeometryVertexBuffers.Reset();
			GeometryIndexBuffers.Reset();
		}

		FRDGBufferRef FindOrCreateCorners(FRDGBuilder& GraphBuilder, const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers>& InBuffers)
		{
			FCornerEntry& Entry = CornerBuffers.FindOrAdd(InBuffers.Get());
			if (Entry.Corners && Entry.Buffers.Pin() == InBuffers)
			{
				return GraphBuilder.RegisterExternalBuffer(Entry.Corners);
			}
			const FRDGBufferRef Buffer = CreateStructuredBuffer(GraphBuilder, TEXT("TattooBuilder.TransferCorners"), sizeof(FVector4f),
				InBuffers->Corners.Num(), InBuffers->Corners.GetData(), InBuffers->Corners.Num() * sizeof(FVector4f));
			Entry.Buffers = InBuffers;
			Entry.Corners = GraphBuilder.ConvertToExternalBuffer(Buffer);
			return Buffer;
		}

		/**
		 * The dilated pixel-id map; built (coverage raster + gutter dilation) when not cached. bOutBuilt tells which.
		 * !bInCache: the map is built for this graph only (transient) and no entry is left behind.
		 */
		FRDGTextureRef FindOrBuildCoverage(FRDGBuilder& GraphBuilder, const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers>& InBuffers,
			FRDGBufferRef InCorners, int32 InResolution, int32 InGutter, bool bInSource, bool bInCache, bool& bOutBuilt)
		{
			using namespace UE::CharacterEditTools::Shaders;
			const FCoverageKey Key{ InBuffers.Get(), InResolution, InGutter, bInSource };
			if (!bInCache)
			{
				Coverage.Remove(Key);
				bOutBuilt = true;
				const FRDGTextureRef TransientIds = CreateTattooIdMap(GraphBuilder, InResolution, bInSource ? TEXT("TattooBuilder.Ids.Source") : TEXT("TattooBuilder.Ids.Target"));
				AddTattooCoveragePass(GraphBuilder, InCorners, InBuffers->GetNumTriangles(), bInSource, TransientIds);
				return AddTattooDilatePass(GraphBuilder, TransientIds, InGutter);
			}
			FCoverageEntry& Entry = Coverage.FindOrAdd(Key);
			Entry.LastUse = SubmitCounter;
			if (Entry.Ids && Entry.Buffers.Pin() == InBuffers)
			{
				bOutBuilt = false;
				return GraphBuilder.RegisterExternalTexture(Entry.Ids);
			}
			bOutBuilt = true;
			const FRDGTextureRef Ids = CreateTattooIdMap(GraphBuilder, InResolution, bInSource ? TEXT("TattooBuilder.Ids.Source") : TEXT("TattooBuilder.Ids.Target"));
			AddTattooCoveragePass(GraphBuilder, InCorners, InBuffers->GetNumTriangles(), bInSource, Ids);
			FRDGTextureRef Dilated = AddTattooDilatePass(GraphBuilder, Ids, InGutter);
			Entry.Buffers = InBuffers;
			Entry.Ids = GraphBuilder.ConvertToExternalTexture(Dilated);
			return Dilated;
		}

		/** Dilated pixel-id map of a skin mask (skin triangles at their output UV), cached like the transfer coverage (bInCache as there). */
		FRDGTextureRef FindOrBuildMaskCoverage(FRDGBuilder& GraphBuilder, const TSharedPtr<const FCharacterTattooBuilderSkinMaskGeometry>& InMask, int32 InResolution,
			int32 InGutter, bool bInCache)
		{
			using namespace UE::CharacterEditTools::Shaders;
			const FCoverageKey Key{ InMask.Get(), InResolution, InGutter, false };
			if (!bInCache)
			{
				Coverage.Remove(Key);
			}
			FCoverageEntry* Entry = bInCache ? &Coverage.FindOrAdd(Key) : nullptr;
			if (Entry)
			{
				Entry->LastUse = SubmitCounter;
				if (Entry->Ids && Entry->Mask.Pin() == InMask)
				{
					return GraphBuilder.RegisterExternalTexture(Entry->Ids);
				}
			}
			TArray<FVector4f> Corners;
			Corners.Reserve(InMask->TargetUVs.Num());
			for (const FVector2f& UV : InMask->TargetUVs)
			{
				Corners.Add(FVector4f(UV.X, UV.Y, UV.X, UV.Y));
			}
			const FRDGBufferRef CornerBuffer = CreateStructuredBuffer(GraphBuilder, TEXT("TattooBuilder.SkinMaskCorners"), sizeof(FVector4f), Corners.Num(), Corners.GetData(),
				Corners.Num() * sizeof(FVector4f));
			const FRDGTextureRef Ids = CreateTattooIdMap(GraphBuilder, InResolution, TEXT("TattooBuilder.Ids.SkinMask"));
			AddTattooCoveragePass(GraphBuilder, CornerBuffer, Corners.Num() / 3, /*bUseSourceUV*/ false, Ids);
			FRDGTextureRef Dilated = AddTattooDilatePass(GraphBuilder, Ids, InGutter);
			if (Entry)
			{
				Entry->Mask = InMask;
				Entry->Ids = GraphBuilder.ConvertToExternalTexture(Dilated);
			}
			return Dilated;
		}

		/** Depth map of a "GPU"-mode stamp, built once per graph and shared by every surface (keyed by the occluders). */
		FRDGTextureRef FindOrBuildStampDepth(FRDGBuilder& GraphBuilder, const FGPUStampPayload& InStamp, int32 InDepthResolution,
			const UE::CharacterEditTools::Shaders::FTattooStampProjectorTransform& InTransform, TMap<FDepthKey, FRDGTextureRef>& InOutGraphDepths)
		{
			using namespace UE::CharacterEditTools::Shaders;
			// Keyed by the occluders and the projector (both identify one stamp's depth map).
			const FCharacterTattooBuilderStampProjector& Projector = *InStamp.Projector;
			uint32 ProjectorHash = GetTypeHash(InDepthResolution);
			for (const FVector3f* Vector : { &Projector.Center, &Projector.Right, &Projector.Up, &Projector.Normal, &Projector.SizeCm })
			{
				ProjectorHash = HashCombine(ProjectorHash, HashCombine(GetTypeHash(Vector->X), HashCombine(GetTypeHash(Vector->Y), GetTypeHash(Vector->Z))));
			}
			const FDepthKey Key{ InStamp.Occluders.Get(), ProjectorHash };
			if (Key.Occluders)
			{
				if (FRDGTextureRef* Found = InOutGraphDepths.Find(Key))
				{
					return *Found;
				}
			}
			FRDGBufferRef Occluders = nullptr;
			int32 NumTriangles = 0;
			if (InStamp.Occluders && InStamp.Occluders->Positions.Num() >= 3)
			{
				NumTriangles = InStamp.Occluders->Positions.Num() / 3;
				Occluders = OccluderBuffers.FindOrCreate(GraphBuilder, InStamp.Occluders, SubmitCounter, [&GraphBuilder, &InStamp, NumTriangles]()
				{
					TArray<FVector4f> Positions;
					Positions.SetNumUninitialized(NumTriangles * 3);
					for (int32 Index = 0; Index < NumTriangles * 3; ++Index)
					{
						const FVector3f& P = InStamp.Occluders->Positions[Index];
						Positions[Index] = FVector4f(P.X, P.Y, P.Z, 1.0f);
					}
					return CreateStructuredBuffer(GraphBuilder, TEXT("TattooBuilder.StampOccluders"), sizeof(FVector4f), Positions.Num(), Positions.GetData(),
						Positions.Num() * sizeof(FVector4f));
				});
			}
			const FRDGTextureRef Depth = AddTattooStampDepthPass(GraphBuilder, Occluders, NumTriangles, InTransform, InDepthResolution);
			if (Key.Occluders)
			{
				InOutGraphDepths.Add(Key, Depth);
			}
			return Depth;
		}

		/** One stamp into InAccum/InMax: "CPU" mode patch raster or "GPU" mode depth + projector raster. */
		void AddStampPasses(FRDGBuilder& GraphBuilder, const FGPUStampPayload& InStamp, const FGPURequestPayload& InRequest, FRDGTextureRef InAccum, FRDGTextureRef InMax,
			FPending* InStagePending, TMap<FDepthKey, FRDGTextureRef>& InOutGraphDepths)
		{
			using namespace UE::CharacterEditTools::Shaders;
			FRHITexture* const Artwork = GetArtworkRHI(InStamp.Resource);
			if (!Artwork)
			{
				return;
			}
			FTattooStampPassParams Params;
			Params.Artwork = Artwork;
			Params.Opacity = InStamp.Opacity;
			Params.MinFacing = InStamp.MinFacing;

			if (InStamp.Projector.IsSet() && InStamp.Geometry && InStamp.ConnectedTriangles)
			{
				const UE::CharacterEditTools::Tattoo::Stamps::FProjectorRows Rows = UE::CharacterEditTools::Tattoo::Stamps::MakeProjectorRows(*InStamp.Projector);
				FTattooStampProjectorTransform Transform;
				Transform.U = Rows.U;
				Transform.V = Rows.V;
				Transform.Depth = Rows.Depth;
				Transform.Normal = Rows.Normal;
				const FRDGTextureRef Depth = FindOrBuildStampDepth(GraphBuilder, InStamp, InRequest.StampDepthResolution, Transform, InOutGraphDepths);
				if (InStagePending)
				{
					AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::StampDepth);
				}

				const FCharacterTattooBuilderStampSurfaceGeometry& Geometry = *InStamp.Geometry;
				TArray<uint32> Triangles;
				Triangles.Reserve(InStamp.ConnectedTriangles->Num());
				for (const int32 Triangle : *InStamp.ConnectedTriangles)
				{
					if (Triangle >= 0 && Triangle < Geometry.GetNumTriangles())
					{
						Triangles.Add(static_cast<uint32>(Triangle));
					}
				}
				if (Triangles.IsEmpty())
				{
					return;
				}
				const FRDGBufferRef Vertices = GeometryVertexBuffers.FindOrCreate(GraphBuilder, InStamp.Geometry, SubmitCounter, [&GraphBuilder, &Geometry]()
				{
					return CreateStructuredBuffer(GraphBuilder, TEXT("TattooBuilder.StampSurfaceVertices"), sizeof(FVector4f), Geometry.Vertices.Num(),
						Geometry.Vertices.GetData(), Geometry.Vertices.Num() * sizeof(FVector4f));
				});
				const FRDGBufferRef Indices = GeometryIndexBuffers.FindOrCreate(GraphBuilder, InStamp.Geometry, SubmitCounter, [&GraphBuilder, &Geometry]()
				{
					return CreateStructuredBuffer(GraphBuilder, TEXT("TattooBuilder.StampSurfaceIndices"), sizeof(uint32), Geometry.Indices.Num(),
						Geometry.Indices.GetData(), Geometry.Indices.Num() * sizeof(uint32));
				});
				const FRDGBufferRef List = TriangleListBuffers.FindOrCreate(GraphBuilder, InStamp.ConnectedTriangles, SubmitCounter, [&GraphBuilder, &Triangles]()
				{
					return CreateStructuredBuffer(GraphBuilder, TEXT("TattooBuilder.StampTriangles"), sizeof(uint32), Triangles.Num(), Triangles.GetData(),
						Triangles.Num() * sizeof(uint32));
				});
				AddTattooStampProjectorPass(GraphBuilder, Vertices, Indices, List, Triangles.Num(), Depth, Transform, InRequest.StampDepthBias, Params, InAccum, InMax);
			}
			else if (InStamp.Patch)
			{
				const FCharacterTattooBuilderStampPatch& Patch = *InStamp.Patch;
				const int32 NumCorners = FMath::Min(Patch.ProjectorCorners.Num(), Patch.TargetUVs.Num()) / 3 * 3;
				if (NumCorners <= 0)
				{
					return;
				}
				const FRDGBufferRef Vertices = PatchBuffers.FindOrCreate(GraphBuilder, InStamp.Patch, SubmitCounter, [&GraphBuilder, &Patch, NumCorners]()
				{
					TArray<FVector4f> Packed;
					Packed.SetNumUninitialized(NumCorners * 2);
					for (int32 Index = 0; Index < NumCorners; ++Index)
					{
						Packed[Index * 2] = Patch.ProjectorCorners[Index];
						Packed[Index * 2 + 1] = FVector4f(Patch.TargetUVs[Index].X, Patch.TargetUVs[Index].Y, 0.0f, 0.0f);
					}
					return CreateStructuredBuffer(GraphBuilder, TEXT("TattooBuilder.StampPatch"), sizeof(FVector4f), Packed.Num(), Packed.GetData(),
						Packed.Num() * sizeof(FVector4f));
				});
				AddTattooStampPatchPass(GraphBuilder, Vertices, NumCorners / 3, Params, InAccum, InMax);
			}
			if (InStagePending)
			{
				AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::Stamp);
			}
		}

		/** Batched accumulate of the UV layers InLayers into InAccum/InMax; only inside *InClip when given (dirty-rect updates). */
		void AddLayerRun(FRDGBuilder& GraphBuilder, const FGPUSurfacePayload& InSurface, TConstArrayView<int32> InLayers, int32 InLayersPerPass,
			FRDGTextureRef InAccum, FRDGTextureRef InMax, const FIntRect* InClip = nullptr)
		{
			using namespace UE::CharacterEditTools::Shaders;
			TArray<FTattooLayerPassParams, TInlineAllocator<MaxTattooLayersPerPass>> Batch;
			FIntRect BatchRect;
			auto FlushBatch = [&]()
			{
				if (!Batch.IsEmpty())
				{
					AddTattooAccumulatePass(GraphBuilder, InAccum, InMax, BatchRect, Batch);
					Batch.Reset();
					BatchRect = FIntRect();
				}
			};
			for (const int32 LayerIndex : InLayers)
			{
				const FGPULayerPayload& Layer = InSurface.Layers[LayerIndex];
				FRHITexture* const Artwork = GetArtworkRHI(Layer.Resource);
				if (!Artwork)
				{
					continue;
				}
				FIntRect LayerRect = Layer.Rect;
				if (InClip)
				{
					LayerRect = DirtyRect::Intersect(LayerRect, *InClip, InSurface.Resolution);
					if (DirtyRect::IsEmpty(LayerRect))
					{
						continue;
					}
				}
#if !UE_BUILD_SHIPPING
				Counters.AccumulatedKPixels += LayerRect.Area() / 1024;
#endif
				FTattooLayerPassParams Params = Layer.Params;
				Params.Artwork = Artwork;
				if (Batch.IsEmpty())
				{
					BatchRect = LayerRect;
				}
				else
				{
					BatchRect.Union(LayerRect);
				}
				Batch.Add(Params);
				if (Batch.Num() >= InLayersPerPass)
				{
					FlushBatch();
				}
			}
			FlushBatch();
		}

		/**
		 * Final pads and resolve: the one place that writes a surface's Color/Alpha targets (the per-pixel output encoding is
		 * TattooResolveOutputs in TattooCommon.ush). Transfer surfaces gather through the dilated target coverage, a skin
		 * mask gathers through the skin coverage, then P/W/M are resolved into the targets: directly into a target with a UAV, else into
		 * a transient of the same format (UNORM view, no sRGB flag: an sRGB colour map gets sRGB-encoded RGB) copied over Out, and
		 * resampled when the size differs from the composite resolution. Composite-sized targets resolve in the last pad gather itself
		 * (CVarTattooBuilderFuseResolve).
		 * Dirty-rect updates (composite-sized targets only) pass InRegion: the target pad runs over PreMask, the mask pad and the
		 * resolve (and copy) over Out, and the target pixels outside Out keep their content.
		 */
		struct FFinalRegion
		{
			FIntRect PreMask;
			FIntRect Out;
		};
		void AddFinalPasses(FRDGBuilder& GraphBuilder, const FGPUSurfacePayload& InSurface, const FGPURequestPayload& InRequest, FPending* InStagePending, FRDGBufferRef InCorners,
			FRDGTextureRef InAccum, FRDGTextureRef InMax, FRHITexture* InColorTexture, FRHITexture* InAlphaTexture, const FFinalRegion* InRegion = nullptr)
		{
			using namespace UE::CharacterEditTools::Shaders;
			const int32 Resolution = InSurface.Resolution;
			const bool bTransfer = InSurface.Transfer && InSurface.Transfer->GetNumTriangles() > 0;
			const bool bMask = InSurface.SkinMask && InSurface.SkinMask->TargetUVs.Num() >= 3;
			const FRDGTextureRef Color = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(InColorTexture, TEXT("TattooBuilder.Color")));
			const FRDGTextureRef Alpha = GraphBuilder.RegisterExternalTexture(CreateRenderTarget(InAlphaTexture, TEXT("TattooBuilder.Alpha")));
			const bool bScaled = Color->Desc.Extent != FIntPoint(Resolution, Resolution) || Alpha->Desc.Extent != Color->Desc.Extent;
			const bool bFuse = !bScaled && CVarTattooBuilderFuseResolve.GetValueOnRenderThread() != 0;
			const FIntRect FullRect(0, 0, Resolution, Resolution);
			check(!InRegion || !bScaled);
			const FIntRect PreMaskRect = InRegion ? InRegion->PreMask : FullRect;
			const FIntRect OutRect = InRegion ? InRegion->Out : FullRect;
#if !UE_BUILD_SHIPPING
			Counters.ResolvedKPixels += OutRect.Area() / 1024;
#endif

			// The resolve writes ColorOut/AlphaOut: the targets, or for a target without a UAV a transient copied into it over OutRect.
			// An sRGB colour target is written through its UNORM bytes, so its RGB is encoded in the shader.
			const bool bColorSRGB = EnumHasAnyFlags(InColorTexture->GetFlags(), TexCreate_SRGB);
			auto MakeWritable = [&GraphBuilder](FRDGTextureRef InTarget, FRHITexture* InTexture, const TCHAR* InName)
			{
				if (EnumHasAnyFlags(InTexture->GetFlags(), TexCreate_UAV) && !EnumHasAnyFlags(InTexture->GetFlags(), TexCreate_SRGB))
				{
					return InTarget;
				}
				return GraphBuilder.CreateTexture(FRDGTextureDesc::Create2D(InTarget->Desc.Extent, InTarget->Desc.Format, FClearValueBinding::None,
					TexCreate_ShaderResource | TexCreate_UAV), InName);
			};
			const FRDGTextureRef ColorOut = MakeWritable(Color, InColorTexture, TEXT("TattooBuilder.Color.Temp"));
			const FRDGTextureRef AlphaOut = MakeWritable(Alpha, InAlphaTexture, TEXT("TattooBuilder.Alpha.Temp"));

			FRDGTextureRef Accum = InAccum;
			FRDGTextureRef Max = InMax;
			bool bResolved = false;
			// One pad gather through InIds; the last one resolves into the targets when fused.
			auto AddPad = [&](FRDGTextureRef InIds, const TCHAR* InName, bool bInLast, const FIntRect& InRect)
			{
				if (bInLast && bFuse)
				{
					AddTattooGatherResolvePass(GraphBuilder, InIds, Accum, Max, ColorOut, AlphaOut, OutRect, bColorSRGB);
					bResolved = true;
					return;
				}
				FRDGTextureRef PaddedAccum = nullptr;
				FRDGTextureRef PaddedMax = nullptr;
				CreateTattooAccumulators(GraphBuilder, Resolution, InName, PaddedAccum, PaddedMax);
				AddTattooGatherPass(GraphBuilder, InIds, Accum, Max, PaddedAccum, PaddedMax, InRect);
				Accum = PaddedAccum;
				Max = PaddedMax;
			};
			if (bTransfer)
			{
				bool bBuilt = false;
				const FRDGTextureRef TargetIds = FindOrBuildCoverage(GraphBuilder, InSurface.Transfer, InCorners, Resolution, InSurface.GutterPixels, false,
					InRequest.bCacheCoverage, bBuilt);
				if (InStagePending)
				{
					AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::CoverageBuild);
				}
				// Without a mask this pad is the last step: only the resolved pixels are needed.
				AddPad(TargetIds, TEXT("TattooBuilder.Accum.Final"), /*bInLast*/ !bMask, bMask ? PreMaskRect : OutRect);
				if (InStagePending)
				{
					AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::Pad);
				}
			}
			if (bMask)
			{
				const FRDGTextureRef MaskIds = FindOrBuildMaskCoverage(GraphBuilder, InSurface.SkinMask, Resolution, InSurface.MaskGutterPixels, InRequest.bCacheCoverage);
				if (InStagePending)
				{
					AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::CoverageBuild);
				}
				AddPad(MaskIds, TEXT("TattooBuilder.Accum.Masked"), /*bInLast*/ true, OutRect);
				if (InStagePending)
				{
					AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::Mask);
				}
			}

			if (!bResolved)
			{
				if (bScaled)
				{
					AddTattooResolveScaledPass(GraphBuilder, Accum, Max, ColorOut, AlphaOut, bColorSRGB);
				}
				else
				{
					AddTattooResolvePass(GraphBuilder, Accum, Max, ColorOut, AlphaOut, OutRect, bColorSRGB);
				}
			}
			// Same pixel format, so the copy moves the bytes (an sRGB target's encoded RGB included); only the resolved rect.
			auto CopyBack = [&GraphBuilder, bScaled, &OutRect](FRDGTextureRef InTemp, FRDGTextureRef InTarget)
			{
				if (InTemp == InTarget)
				{
					return;
				}
				FRHICopyTextureInfo CopyInfo;
				if (!bScaled)
				{
					const FIntRect Rect(OutRect.Min.ComponentMax(FIntPoint::ZeroValue), OutRect.Max.ComponentMin(InTarget->Desc.Extent));
					if (Rect.Width() <= 0 || Rect.Height() <= 0)
					{
						return;
					}
					CopyInfo.SourcePosition = FIntVector(Rect.Min.X, Rect.Min.Y, 0);
					CopyInfo.DestPosition = CopyInfo.SourcePosition;
					CopyInfo.Size = FIntVector(Rect.Width(), Rect.Height(), 1);
				}
				AddCopyTexturePass(GraphBuilder, InTemp, InTarget, CopyInfo);
			};
			CopyBack(ColorOut, Color);
			CopyBack(AlphaOut, Alpha);
			GraphBuilder.SetTextureAccessFinal(Color, ERHIAccess::SRVMask);
			GraphBuilder.SetTextureAccessFinal(Alpha, ERHIAccess::SRVMask);
			if (InStagePending)
			{
				AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::Resolve);
			}
		}

		const DirtyRect::FTransferGrid& FindOrBuildTransferGrid(const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers>& InBuffers)
		{
			FTransferGridEntry& Entry = TransferGrids.FindOrAdd(InBuffers.Get());
			if (!Entry.Grid || Entry.Buffers.Pin() != InBuffers)
			{
				Entry.Buffers = InBuffers;
				Entry.Grid = MakeUnique<DirtyRect::FTransferGrid>();
				Entry.Grid->Build(*InBuffers);
			}
			return *Entry.Grid;
		}

		/**
		 * Dirty-rect update of a surface without stamps whose targets hold this compositor's previous update: only the pixels whose
		 * value can depend on InDirty (UV space) are recomputed and resolved. Intermediates stay transient; each is computed over the
		 * region its consumer reads (backwards: resolve <- mask pad <- target pad <- transfer raster <- source pad <- accumulate).
		 * Returns false (nothing added) when the regions are so large that the full path is cheaper.
		 */
		bool AddSurfacePassesDirty(FRDGBuilder& GraphBuilder, const FGPUSurfacePayload& InSurface, const FGPURequestPayload& InRequest, FPending* InStagePending,
			const FIntRect& InDirty, FRHITexture* InColorTexture, FRHITexture* InAlphaTexture)
		{
			using namespace UE::CharacterEditTools::Shaders;
			using namespace DirtyRect;
			const int32 Res = InSurface.Resolution;
			const bool bTransfer = InSurface.Transfer && InSurface.Transfer->GetNumTriangles() > 0;
			const bool bMask = InSurface.SkinMask && InSurface.SkinMask->TargetUVs.Num() >= 3;
			const int32 Gutter = bTransfer ? InSurface.GutterPixels : 0;
			const int32 MaskGutter = bMask ? InSurface.MaskGutterPixels : 0;

			FFinalRegion Region;	// Out: resolved pixels; PreMask: target-space accumulation after the target pad, read by the mask pad
			FIntRect TargetNeed;	// transfer raster output, read by the target pad
			FIntRect SourceNeed;	// padded source, sampled by the transfer raster
			FIntRect Accumulate;	// layers accumulated
			if (bTransfer)
			{
				const FTransferGrid& Grid = FindOrBuildTransferGrid(InSurface.Transfer);
				// Forward: the source pad spreads by Gutter, the raster moves the changed source texels to their target footprint, the pads spread on.
				// Transfer sampling is bilinear, so a changed source texel can affect triangles just across a grid-cell boundary.
				const FIntRect PaddedDirty = Expand(InDirty, Gutter + 1, Res);
				const FIntRect TargetDirty = ToPixels(FTransferGrid::Query(Grid.SourceToTarget, ToUV(PaddedDirty, Res)), Res);
				Region.Out = Expand(TargetDirty, Gutter + MaskGutter, Res);
				// Backward: what each producer must compute so that every read is valid.
				Region.PreMask = Expand(Region.Out, MaskGutter, Res);
				TargetNeed = Expand(Region.PreMask, Gutter, Res);
				SourceNeed = ToPixels(FTransferGrid::Query(Grid.TargetToSource, ToUV(TargetNeed, Res)), Res);
				Accumulate = Expand(SourceNeed, Gutter, Res);
			}
			else
			{
				Region.Out = Expand(InDirty, MaskGutter, Res);
				Region.PreMask = Expand(Region.Out, MaskGutter, Res);
				Accumulate = Region.PreMask;
			}
			if (IsEmpty(Region.Out))
			{
				// The change can't reach any output pixel (e.g. outside every transfer triangle).
				return true;
			}
			// The rect passes cost more per pixel than the full ones (extra clears, scissored raster of every triangle): when the
			// regions cover a large part of the map (wide transfer footprints), the full path is cheaper.
			const int64 FullArea = int64(Res) * Res;
			if (int64(Region.Out.Area()) * 4 > FullArea || int64(Accumulate.Area()) * 2 > FullArea)
			{
				return false;
			}
			RDG_EVENT_SCOPE(GraphBuilder, "TattooDirty out %dx%d accumulate %dx%d", Region.Out.Width(), Region.Out.Height(), Accumulate.Width(), Accumulate.Height());

			FRDGTextureRef Accum = nullptr;
			FRDGTextureRef Max = nullptr;
			CreateTattooAccumulators(GraphBuilder, Res, TEXT("TattooBuilder.Accum"), Accum, Max);
			AddTattooClearPass(GraphBuilder, Accum, Max, Accumulate);
			TArray<int32> Layers;
			for (const UE::CharacterEditTools::Tattoo::Stamps::FContribution& Contribution : InSurface.Order)
			{
				Layers.Add(Contribution.Index);
			}
			AddLayerRun(GraphBuilder, InSurface, Layers, InRequest.LayersPerPass, Accum, Max, &Accumulate);
			if (InStagePending)
			{
				AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::Composite);
			}
			FRDGBufferRef Corners = nullptr;
			if (bTransfer)
			{
				Corners = FindOrCreateCorners(GraphBuilder, InSurface.Transfer);
				bool bBuilt = false;
				const FRDGTextureRef SourceIds = FindOrBuildCoverage(GraphBuilder, InSurface.Transfer, Corners, Res, InSurface.GutterPixels, true, InRequest.bCacheCoverage, bBuilt);
				if (InStagePending)
				{
					AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::CoverageBuild);
				}
				FRDGTextureRef PaddedAccum = nullptr;
				FRDGTextureRef PaddedMax = nullptr;
				CreateTattooAccumulators(GraphBuilder, Res, TEXT("TattooBuilder.Accum.Padded"), PaddedAccum, PaddedMax);
				AddTattooGatherPass(GraphBuilder, SourceIds, Accum, Max, PaddedAccum, PaddedMax, SourceNeed);
				if (InStagePending)
				{
					AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::Pad);
				}
				FRDGTextureRef TargetAccum = nullptr;
				FRDGTextureRef TargetMax = nullptr;
				CreateTattooAccumulators(GraphBuilder, Res, TEXT("TattooBuilder.Accum.Target"), TargetAccum, TargetMax);
				AddTattooTransferPass(GraphBuilder, Corners, InSurface.Transfer->GetNumTriangles(), PaddedAccum, PaddedMax, TargetAccum, TargetMax, TargetNeed);
				if (InStagePending)
				{
					AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::Transfer);
				}
				Accum = TargetAccum;
				Max = TargetMax;
			}
			AddFinalPasses(GraphBuilder, InSurface, InRequest, InStagePending, Corners, Accum, Max, InColorTexture, InAlphaTexture, &Region);
			return true;
		}

		/**
		 * Dirty-rect recomposite: compares InSurface with the history of its targets and records the new one. Returns true when the
		 * surface is done (unchanged: nothing rendered; or rendered by the dirty path), false when the full path must run.
		 */
		bool TryDirtyUpdate(FRDGBuilder& GraphBuilder, const FGPUSurfacePayload& InSurface, const FGPURequestPayload& InRequest, FPending* InStagePending,
			FRHITexture* InColorTexture, FRHITexture* InAlphaTexture)
		{
			const int32 Resolution = InSurface.Resolution;
			// Stamps, targets of another size, one-off targets: full path, and no history (the targets' content is not tracked). Targets
			// without UAVs (sRGB colour) are written through a transient copied over the dirty rect only, so they qualify.
			const bool bSameSize = InColorTexture->GetDesc().Extent == FIntPoint(Resolution, Resolution) && InAlphaTexture->GetDesc().Extent == FIntPoint(Resolution, Resolution);
			const bool bEligible = CVarTattooBuilderDirtyRect.GetValueOnRenderThread() != 0 && InRequest.bKeepTargetHistory && InSurface.Stamps.IsEmpty() && bSameSize;
			if (!bEligible)
			{
				Histories.Remove(InColorTexture);
				return false;
			}

			TArray<DirtyRect::FLayerSignature> Layers;
			Layers.Reserve(InSurface.Order.Num());
			for (const UE::CharacterEditTools::Tattoo::Stamps::FContribution& Contribution : InSurface.Order)
			{
				const FGPULayerPayload& Layer = InSurface.Layers[Contribution.Index];
				DirtyRect::FLayerSignature& Signature = Layers.AddDefaulted_GetRef();
				Signature.Center = Layer.Params.Center;
				Signature.Size = Layer.Params.Size;
				Signature.Angle = Layer.Params.AngleRadians;
				Signature.Opacity = Layer.Params.Opacity;
				Signature.Resource = Layer.Resource;
				Signature.Artwork = GetArtworkRHI(Layer.Resource);
				Signature.ArtworkRevision = Layer.ArtworkRevision;
				// A layer without a usable artwork renders nothing.
				Signature.Rect = Signature.Artwork.IsValid() ? Layer.Rect : FIntRect();
			}
			const TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Transfer = InSurface.Transfer && InSurface.Transfer->GetNumTriangles() > 0
				? InSurface.Transfer : nullptr;
			const TSharedPtr<const FCharacterTattooBuilderSkinMaskGeometry> Mask = InSurface.SkinMask && InSurface.SkinMask->TargetUVs.Num() >= 3
				? InSurface.SkinMask : nullptr;
			const DirtyRect::FSurfaceHistory* History = Histories.Find(InColorTexture);
			const bool bComparable = History && History->Alpha.GetReference() == InAlphaTexture && History->TargetGeneration == InSurface.TargetGeneration
				&& History->Resolution == Resolution && History->Transfer.Pin() == Transfer && History->Gutter == InSurface.GutterPixels && History->Mask.Pin() == Mask
				&& History->MaskGutter == InSurface.MaskGutterPixels;
			FIntRect Dirty;
			if (bComparable)
			{
				const int32 Num = FMath::Max(History->Layers.Num(), Layers.Num());
				for (int32 Index = 0; Index < Num; ++Index)
				{
					const DirtyRect::FLayerSignature* Old = History->Layers.IsValidIndex(Index) ? &History->Layers[Index] : nullptr;
					const DirtyRect::FLayerSignature* New = Layers.IsValidIndex(Index) ? &Layers[Index] : nullptr;
					if (Old && New && *Old == *New)
					{
						continue;
					}
					Dirty = DirtyRect::Union(Dirty, Old ? Old->Rect : FIntRect());
					Dirty = DirtyRect::Union(Dirty, New ? New->Rect : FIntRect());
				}
			}
			DirtyRect::FSurfaceHistory& Updated = Histories.FindOrAdd(InColorTexture);
			Updated.Color = InColorTexture;
			Updated.Alpha = InAlphaTexture;
			Updated.TargetGeneration = InSurface.TargetGeneration;
			Updated.Resolution = Resolution;
			Updated.Transfer = Transfer;
			Updated.Gutter = InSurface.GutterPixels;
			Updated.Mask = Mask;
			Updated.MaskGutter = InSurface.MaskGutterPixels;
			Updated.Layers = MoveTemp(Layers);
			Updated.LastUse = SubmitCounter;
			if (!bComparable)
			{
				return false;
			}
			if (DirtyRect::IsEmpty(Dirty))
			{
#if !UE_BUILD_SHIPPING
				++Counters.SkippedSurfaces;
#endif
				return true;
			}
			// A UV change covering half the map or more gains nothing: full path.
			if (int64(Dirty.Area()) * 2 < int64(Resolution) * Resolution && AddSurfacePassesDirty(GraphBuilder, InSurface, InRequest, InStagePending, Dirty, InColorTexture, InAlphaTexture))
			{
#if !UE_BUILD_SHIPPING
				++Counters.DirtySurfaces;
#endif
				return true;
			}
			return false;
		}

		void AddSurfacePasses(FRDGBuilder& GraphBuilder, const FGPUSurfacePayload& InSurface, const FGPURequestPayload& InRequest, FPending* InStagePending,
			TMap<FDepthKey, FRDGTextureRef>& InOutGraphDepths, bool& bOutSucceeded)
		{
			using namespace UE::CharacterEditTools::Shaders;

			FRHITexture* ColorTexture = InSurface.Color ? InSurface.Color->GetRenderTargetTexture().GetReference() : nullptr;
			FRHITexture* AlphaTexture = InSurface.Alpha ? InSurface.Alpha->GetRenderTargetTexture().GetReference() : nullptr;
			if (!ColorTexture || !AlphaTexture)
			{
				UE_LOGF(LogCharacterTattooBuilderGPU, Verbose, "Tattoo GPU compositor: surface %ls has no initialised targets; skipped.", *InSurface.Surface.ToString());
				bOutSucceeded = false;
				return;
			}
			const int32 Resolution = InSurface.Resolution;
			const int32 LayersPerPass = InRequest.LayersPerPass;
			RDG_EVENT_SCOPE(GraphBuilder, "TattooSurface %s %dx%d", *InSurface.Surface.ToString(), Resolution, Resolution);

			if (TryDirtyUpdate(GraphBuilder, InSurface, InRequest, InStagePending, ColorTexture, AlphaTexture))
			{
				return;
			}
#if !UE_BUILD_SHIPPING
			++Counters.FullSurfaces;
#endif

			// 1. Clear the target-space accumulators T.
			FRDGTextureRef Accum = nullptr;
			FRDGTextureRef Max = nullptr;
			CreateTattooAccumulators(GraphBuilder, Resolution, TEXT("TattooBuilder.Accum"), Accum, Max);
			AddTattooClearPass(GraphBuilder, Accum, Max);

			const bool bTransfer = InSurface.Transfer && InSurface.Transfer->GetNumTriangles() > 0;
			const FRDGBufferRef Corners = bTransfer ? FindOrCreateCorners(GraphBuilder, InSurface.Transfer) : nullptr;
			FRDGTextureRef SourceIds = nullptr;
			auto GetSourceIds = [&]()
			{
				if (!SourceIds)
				{
					bool bBuilt = false;
					SourceIds = FindOrBuildCoverage(GraphBuilder, InSurface.Transfer, Corners, Resolution, InSurface.GutterPixels, true, InRequest.bCacheCoverage, bBuilt);
					if (InStagePending)
					{
						AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::CoverageBuild);
					}
				}
				return SourceIds;
			};
			// Source pad + transfer raster of a run accumulated in TattooUV, into OutAccum/OutMax (cleared by the transfer pass).
			auto TransferRun = [&](FRDGTextureRef InAccum, FRDGTextureRef InMax, FRDGTextureRef OutAccum, FRDGTextureRef OutMax)
			{
				const FRDGTextureRef Ids = GetSourceIds();
				FRDGTextureRef PaddedAccum = nullptr;
				FRDGTextureRef PaddedMax = nullptr;
				CreateTattooAccumulators(GraphBuilder, Resolution, TEXT("TattooBuilder.Accum.Padded"), PaddedAccum, PaddedMax);
				AddTattooGatherPass(GraphBuilder, Ids, InAccum, InMax, PaddedAccum, PaddedMax);
				if (InStagePending)
				{
					AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::Pad);
				}
				AddTattooTransferPass(GraphBuilder, Corners, InSurface.Transfer->GetNumTriangles(), PaddedAccum, PaddedMax, OutAccum, OutMax);
				if (InStagePending)
				{
					AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::Transfer);
				}
			};

			if (InSurface.Stamps.IsEmpty())
			{
				// Fast path (no stamps): every UV layer batched into T, then (Transfer) transferred straight into the target accumulators.
				TArray<int32> Layers;
				for (const UE::CharacterEditTools::Tattoo::Stamps::FContribution& Contribution : InSurface.Order)
				{
					Layers.Add(Contribution.Index);
				}
				AddLayerRun(GraphBuilder, InSurface, Layers, LayersPerPass, Accum, Max);
				if (InStagePending)
				{
					AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::Composite);
				}
				if (bTransfer && !Layers.IsEmpty())
				{
					FRDGTextureRef TargetAccum = nullptr;
					FRDGTextureRef TargetMax = nullptr;
					CreateTattooAccumulators(GraphBuilder, Resolution, TEXT("TattooBuilder.Accum.Target"), TargetAccum, TargetMax);
					TransferRun(Accum, Max, TargetAccum, TargetMax);
					Accum = TargetAccum;
					Max = TargetMax;
				}
			}
			else
			{
				// 2. Ordered contributions: UV runs and stamps in stack order. Native: UV runs accumulate in T in place. Transfer: each
				// run goes through scratch S, source pad, transfer into R, then the mixed_baker merge R -> T. Stamps blend into T.
				int32 Next = 0;
				while (Next < InSurface.Order.Num())
				{
					if (!InSurface.Order[Next].bStamp)
					{
						TArray<int32> Run;
						while (Next < InSurface.Order.Num() && !InSurface.Order[Next].bStamp)
						{
							Run.Add(InSurface.Order[Next++].Index);
						}
						if (!bTransfer)
						{
							AddLayerRun(GraphBuilder, InSurface, Run, LayersPerPass, Accum, Max);
							if (InStagePending)
							{
								AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::Composite);
							}
							continue;
						}
						FRDGTextureRef ScratchAccum = nullptr;
						FRDGTextureRef ScratchMax = nullptr;
						CreateTattooAccumulators(GraphBuilder, Resolution, TEXT("TattooBuilder.Accum.Run"), ScratchAccum, ScratchMax);
						AddTattooClearPass(GraphBuilder, ScratchAccum, ScratchMax);
						AddLayerRun(GraphBuilder, InSurface, Run, LayersPerPass, ScratchAccum, ScratchMax);
						if (InStagePending)
						{
							AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::Composite);
						}
						FRDGTextureRef RunAccum = nullptr;
						FRDGTextureRef RunMax = nullptr;
						CreateTattooAccumulators(GraphBuilder, Resolution, TEXT("TattooBuilder.Accum.RunTarget"), RunAccum, RunMax);
						TransferRun(ScratchAccum, ScratchMax, RunAccum, RunMax);
						AddTattooMergePass(GraphBuilder, RunAccum, RunMax, Accum, Max);
						if (InStagePending)
						{
							AddTimestamp(GraphBuilder, *InStagePending, EGPUStage::Merge);
						}
						continue;
					}
					AddStampPasses(GraphBuilder, InSurface.Stamps[InSurface.Order[Next++].Index], InRequest, Accum, Max, InStagePending, InOutGraphDepths);
				}
			}

			// 3. Final pads and resolve into the persistent targets.
			AddFinalPasses(GraphBuilder, InSurface, InRequest, InStagePending, Corners, Accum, Max, ColorTexture, AlphaTexture);
		}

		/** Delivers the finished requests in order. bInWait blocks until the GPU finished all of them. */
		void Poll(FRHICommandListImmediate& RHICmdList, bool bInWait)
		{
			if (Pending.IsEmpty())
			{
				return;
			}
			if (bInWait)
			{
				RHICmdList.SubmitAndBlockUntilGPUIdle();
			}

			const double TimestampScale = GetTimestampScale();
			int32 NumDone = 0;
			for (FPending& Entry : Pending)
			{
				uint64 EndMicros = 0;
				bool bDone = false;
				if (Entry.EndQuery)
				{
					bDone = RHIGetRenderQueryResult(Entry.EndQuery, EndMicros, bInWait);
				}
				else if (Entry.Fence)
				{
					bDone = Entry.Fence->Poll();
					const double WaitStart = FPlatformTime::Seconds();
					while (!bDone && bInWait && FPlatformTime::Seconds() - WaitStart < 10.0)
					{
						FPlatformProcess::SleepNoStats(0.0005f);
						bDone = Entry.Fence->Poll();
					}
				}
				else
				{
					bDone = true;
				}
				if (!bDone)
				{
					break;
				}

				FCompositorCompletions::FItem& Item = Entry.Item;
				uint64 BeginMicros = 0;
				if (Entry.EndQuery && Entry.BeginQuery && RHIGetRenderQueryResult(Entry.BeginQuery, BeginMicros, true) && EndMicros >= BeginMicros)
				{
					Item.Stats.GpuMs = (EndMicros - BeginMicros) * TimestampScale / 1000.0;
					Item.StageTimings.TotalMs = Item.Stats.GpuMs;
				}
				if (!Entry.Marks.IsEmpty() && BeginMicros > 0)
				{
					Item.StageTimings.CompositeMs = Item.StageTimings.CoverageBuildMs = Item.StageTimings.PadMs = 0.0;
					Item.StageTimings.TransferMs = Item.StageTimings.ResolveMs = 0.0;
					Item.StageTimings.StampMs = Item.StageTimings.StampDepthMs = Item.StageTimings.MergeMs = Item.StageTimings.MaskMs = 0.0;
					uint64 Previous = BeginMicros;
					for (TPair<EGPUStage, FRenderQueryRHIRef>& Mark : Entry.Marks)
					{
						uint64 Micros = Previous;
						RHIGetRenderQueryResult(Mark.Value, Micros, true);
						const double Ms = Micros >= Previous ? (Micros - Previous) * TimestampScale / 1000.0 : 0.0;
						Previous = FMath::Max(Previous, Micros);
						switch (Mark.Key)
						{
						case EGPUStage::Composite:
							Item.StageTimings.CompositeMs += Ms;
							break;
						case EGPUStage::CoverageBuild:
							Item.StageTimings.CoverageBuildMs += Ms;
							break;
						case EGPUStage::Pad:
							Item.StageTimings.PadMs += Ms;
							break;
						case EGPUStage::Transfer:
							Item.StageTimings.TransferMs += Ms;
							break;
						case EGPUStage::Resolve:
							Item.StageTimings.ResolveMs += Ms;
							break;
						case EGPUStage::Stamp:
							Item.StageTimings.StampMs += Ms;
							break;
						case EGPUStage::StampDepth:
							Item.StageTimings.StampDepthMs += Ms;
							break;
						case EGPUStage::Merge:
							Item.StageTimings.MergeMs += Ms;
							break;
						case EGPUStage::Mask:
							Item.StageTimings.MaskMs += Ms;
							break;
						}
						ReleaseQuery(Mark.Value);
					}
				}
				ReleaseQuery(Entry.BeginQuery);
				ReleaseQuery(Entry.EndQuery);
				Completions->Push(MoveTemp(Item));
				++NumDone;
			}
			if (NumDone > 0)
			{
				Pending.RemoveAt(0, NumDone);
				NumPending.store(Pending.Num());
			}
		}

		void Execute(FRHICommandListImmediate& RHICmdList, FGPURequestPayload& InPayload)
		{
			Poll(RHICmdList, /*bInWait*/ false);
			++SubmitCounter;
			PruneCaches();

			if (InPayload.bStageTimings)
			{
				// Benchmark mode: start from an idle GPU so the wall time below covers this graph only.
				RHICmdList.SubmitAndBlockUntilGPUIdle();
			}
			const double Start = FPlatformTime::Seconds();
			FPending Entry;
			Entry.Item = MoveTemp(InPayload.Item);
			Entry.BeginQuery = AllocateQuery();
			if (Entry.BeginQuery)
			{
				RHICmdList.EndRenderQuery(Entry.BeginQuery);
			}
			{
				FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("TattooComposite r%lld", Entry.Item.Revision));
				{
					RDG_EVENT_SCOPE_STAT(GraphBuilder, TattooComposite, "TattooComposite");
					// Depth maps of "GPU"-mode stamps, shared by the surfaces of this graph (the seam is continuous by construction).
					TMap<FDepthKey, FRDGTextureRef> GraphDepths;
					bool bSucceeded = true;
					for (const FGPUSurfacePayload& Surface : InPayload.Surfaces)
					{
						if (Surface.Stamps.IsEmpty())
						{
							AddSurfacePasses(GraphBuilder, Surface, InPayload, InPayload.bStageTimings ? &Entry : nullptr, GraphDepths, bSucceeded);
						}
						else
						{
							RDG_EVENT_SCOPE_STAT(GraphBuilder, TattooStamp, "TattooStamp");
							AddSurfacePasses(GraphBuilder, Surface, InPayload, InPayload.bStageTimings ? &Entry : nullptr, GraphDepths, bSucceeded);
						}
					}
					Entry.Item.Stats.bSucceeded &= bSucceeded;
				}
				GraphBuilder.Execute();
			}
			PruneCaches();
			Entry.EndQuery = AllocateQuery();
			if (Entry.EndQuery)
			{
				RHICmdList.EndRenderQuery(Entry.EndQuery);
			}
			else
			{
				Entry.Fence = RHICreateGPUFence(TEXT("TattooComposite"));
				RHICmdList.WriteGPUFence(Entry.Fence);
			}
			Entry.Item.Stats.RenderThreadMs = (FPlatformTime::Seconds() - Start) * 1000.0;
			if (InPayload.bStageTimings)
			{
				RHICmdList.SubmitAndBlockUntilGPUIdle();
				Entry.Item.StageTimings.GpuWallMs = (FPlatformTime::Seconds() - Start) * 1000.0;
			}
			Pending.Add(MoveTemp(Entry));
			NumPending.store(Pending.Num());
			RHICmdList.ImmediateFlush(EImmediateFlushType::DispatchToRHIThread);
		}

		TSharedRef<FCompositorCompletions> Completions;
		TMap<FCoverageKey, FCoverageEntry> Coverage;
		TMap<const FCharacterTattooBuilderUVTransferBuffers*, FCornerEntry> CornerBuffers;
		/** Dirty-rect recomposite: the previous update per Color target, and the footprint grid per transfer buffers object. */
		TMap<const FRHITexture*, DirtyRect::FSurfaceHistory> Histories;
		struct FTransferGridEntry
		{
			TWeakPtr<const FCharacterTattooBuilderUVTransferBuffers> Buffers;
			TUniquePtr<DirtyRect::FTransferGrid> Grid;
		};
		TMap<const FCharacterTattooBuilderUVTransferBuffers*, FTransferGridEntry> TransferGrids;
#if !UE_BUILD_SHIPPING
		/** Cumulative path counters (FCharacterTattooBuilderGPUCompositor::FCacheStats). */
		struct FCounters
		{
			int64 FullSurfaces = 0;
			int64 DirtySurfaces = 0;
			int64 SkippedSurfaces = 0;
			int64 ResolvedKPixels = 0;
			int64 AccumulatedKPixels = 0;
		};
		FCounters Counters;
#endif
		TOwnedBufferCache<FCharacterTattooBuilderStampPatch> PatchBuffers;
		TOwnedBufferCache<FCharacterTattooBuilderStampOccluders> OccluderBuffers;
		TOwnedBufferCache<TArray<int32>> TriangleListBuffers;
		TOwnedBufferCache<FCharacterTattooBuilderStampSurfaceGeometry> GeometryVertexBuffers;
		TOwnedBufferCache<FCharacterTattooBuilderStampSurfaceGeometry> GeometryIndexBuffers;
		/** Execute() count (cache recency). */
		uint64 SubmitCounter = 0;
		TArray<FPending> Pending;
		TArray<FRenderQueryRHIRef> FreeQueries;
		std::atomic<int32> NumPending = 0;
	};
}

FCharacterTattooBuilderGPUCompositor::FCharacterTattooBuilderGPUCompositor()
	: Completions(MakeShared<UE::CharacterEditTools::Tattoo::Private::FCompositorCompletions>())
	, RenderState(MakeShared<UE::CharacterEditTools::Tattoo::Private::FGPUCompositorRenderState>(Completions))
{
	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FCharacterTattooBuilderGPUCompositor::Tick));
}

FCharacterTattooBuilderGPUCompositor::~FCharacterTattooBuilderGPUCompositor()
{
	FTSTicker::RemoveTicker(TickerHandle);
	// Release the render-thread state (pooled textures, buffers, queries) on the render thread, after the work queued before.
	ENQUEUE_RENDER_COMMAND(TattooCompositeReleaseState)([State = MoveTemp(RenderState)](FRHICommandListImmediate& RHICmdList) mutable
	{
		State.Reset();
	});
}

bool FCharacterTattooBuilderGPUCompositor::IsAvailable()
{
	return UE::CharacterEditTools::Shaders::IsTattooBuilderShadersAvailable();
}

ECharacterTattooBuilderBackend FCharacterTattooBuilderGPUCompositor::GetBackend() const
{
	return ECharacterTattooBuilderBackend::GPU;
}

void FCharacterTattooBuilderGPUCompositor::Submit(FCharacterTattooBuilderCompositeRequest&& InRequest, FOnCharacterTattooBuilderCompositeDone InOnDone)
{
	using namespace UE::CharacterEditTools::Tattoo::Private;
	using namespace UE::CharacterEditTools::Tattoo::Stamps;
	check(IsInGameThread());
	const double SubmitSeconds = FPlatformTime::Seconds();

	FGPURequestPayload Payload;
	Payload.Item.Revision = InRequest.Revision;
	Payload.Item.SubmitSeconds = SubmitSeconds;
	Payload.Item.OnDone = MoveTemp(InOnDone);
	Payload.Item.Stats.GpuMs = -1.0;
	// The request carries the config's LayersPerPass; the CVar only overrides it.
	const int32 LayersOverride = CVarTattooBuilderLayersPerPass.GetValueOnGameThread();
	const int32 LayersPerPass = LayersOverride > 0 ? LayersOverride : (InRequest.LayersPerPass > 0 ? InRequest.LayersPerPass : UE::CharacterEditTools::Shaders::MaxTattooLayersPerPass);
	Payload.LayersPerPass = FMath::Clamp(LayersPerPass, 1, UE::CharacterEditTools::Shaders::MaxTattooLayersPerPass);
	Payload.StampDepthResolution = FMath::Clamp(InRequest.StampDepthResolution, 128, 4096);
	Payload.StampDepthBias = FMath::Max(0.0f, InRequest.StampDepthBias);
	Payload.bStageTimings = bCollectStageTimings;
	Payload.bCacheCoverage = InRequest.bCacheCoverage;
	Payload.bKeepTargetHistory = InRequest.bKeepTargetHistory;

	for (const FCharacterTattooBuilderSurfaceRequest& Surface : InRequest.Surfaces)
	{
		if (!Surface.ColorTarget || !Surface.AlphaTarget || Surface.Resolution <= 0)
		{
			Payload.Item.Stats.bSucceeded = false;
			continue;
		}
		FGPUSurfacePayload& SurfacePayload = Payload.Surfaces.AddDefaulted_GetRef();
		SurfacePayload.Surface = Surface.Surface;
		SurfacePayload.Resolution = Surface.Resolution;
		SurfacePayload.Color = Surface.ColorTarget->GameThread_GetRenderTargetResource();
		SurfacePayload.Alpha = Surface.AlphaTarget->GameThread_GetRenderTargetResource();
		SurfacePayload.TargetGeneration = Surface.TargetGeneration;
		bool bMissingTransfer = false;
		if (Surface.Transfer.IsSet())
		{
			SurfacePayload.Transfer = Surface.Transfer->Buffers;
			SurfacePayload.GutterPixels = FMath::Clamp(Surface.Transfer->GutterPixels, 0, UE::CharacterEditTools::Shaders::MaxTattooGutterPixels);
			// No transfer triangles: no correct mesh-UV result, so the UV layers are dropped rather than showing TattooUV on UV0.
			bMissingTransfer = !SurfacePayload.Transfer || SurfacePayload.Transfer->GetNumTriangles() <= 0;
			if (bMissingTransfer && !Surface.Layers.IsEmpty())
			{
				UE_LOGF(LogCharacterTattooBuilderGPU, Warning, "Tattoo GPU compositor: surface %ls asks for a UV transfer without transfer buffers; its UV layers are cleared.",
					*Surface.Surface.ToString());
			}
		}
		if (Surface.SkinMask && Surface.SkinMask->TargetUVs.Num() >= 3)
		{
			SurfacePayload.SkinMask = Surface.SkinMask;
			SurfacePayload.MaskGutterPixels = GetSkinMaskGutter(Surface);
		}

		TArray<FContribution> Order;
		SortContributions(Surface, Order);
		for (const FContribution& Contribution : Order)
		{
			if (!Contribution.bStamp)
			{
				const FCharacterTattooBuilderCompositeLayer& Layer = Surface.Layers[Contribution.Index];
				if (bMissingTransfer || !Layer.Artwork || Layer.Opacity <= 0.0f)
				{
					continue;
				}
				const FIntRect Rect = UE::CharacterEditTools::Shaders::GetTattooLayerPixelRect(Layer.Center, Layer.Size, Layer.AngleRadians, Surface.Resolution);
				if (Rect.Area() <= 0)
				{
					continue;
				}
#if WITH_EDITOR
				if (Layer.Artwork->IsDefaultTexture())
				{
					// The texture compiler still serves the placeholder: the result would show it. The tool waits for readiness.
					UE_LOGF(LogCharacterTattooBuilderGPU, Warning, "Tattoo GPU compositor: artwork '%ls' is still compiling; revision %lld samples its placeholder.",
						*Layer.Artwork->GetPathName(), InRequest.Revision);
				}
#endif
				FGPULayerPayload& LayerPayload = SurfacePayload.Layers.AddDefaulted_GetRef();
				LayerPayload.Params.Center = Layer.Center;
				LayerPayload.Params.Size = Layer.Size;
				LayerPayload.Params.AngleRadians = Layer.AngleRadians;
				LayerPayload.Params.Opacity = Layer.Opacity;
				LayerPayload.Resource = Layer.Artwork->GetResource();
				LayerPayload.ArtworkRevision = Layer.Artwork->GetLightingGuid();
				LayerPayload.Rect = Rect;
				SurfacePayload.Order.Add({ false, SurfacePayload.Layers.Num() - 1 });
				continue;
			}

			const FCharacterTattooBuilderCompositeStamp& Stamp = Surface.Stamps[Contribution.Index];
			if (!Stamp.Artwork || Stamp.Opacity <= 0.0f || !Stamp.Artwork->GetResource())
			{
				continue;
			}
			const bool bProjector = IsProjectorMode(Stamp);
			if (!bProjector && (!Stamp.Patch || Stamp.Patch->TargetUVs.Num() < 3))
			{
				continue;
			}
			FGPUStampPayload& StampPayload = SurfacePayload.Stamps.AddDefaulted_GetRef();
			StampPayload.Resource = Stamp.Artwork->GetResource();
			StampPayload.Opacity = Stamp.Opacity;
			StampPayload.MinFacing = Stamp.MinFacing;
			if (bProjector)
			{
				StampPayload.Projector = Stamp.Projector;
				StampPayload.ConnectedTriangles = Stamp.ConnectedTriangles;
				StampPayload.Occluders = Stamp.Occluders;
				StampPayload.Geometry = Stamp.SurfaceGeometry;
			}
			else
			{
				StampPayload.Patch = Stamp.Patch;
			}
			SurfacePayload.Order.Add({ true, SurfacePayload.Stamps.Num() - 1 });
		}
	}
	Payload.Item.Stats.GameThreadMs = (FPlatformTime::Seconds() - SubmitSeconds) * 1000.0;

	const bool bNeedsStamps = Payload.Surfaces.ContainsByPredicate([](const FGPUSurfacePayload& InSurface) { return !InSurface.Stamps.IsEmpty(); });
	if (!IsAvailable() || (bNeedsStamps && !UE::CharacterEditTools::Shaders::IsTattooStampShadersAvailable()))
	{
		UE_LOGF(LogCharacterTattooBuilderGPU, Warning, "Tattoo GPU compositor: shaders unavailable on this RHI; revision %lld not rendered.", InRequest.Revision);
		Payload.Item.Stats.bSucceeded = false;
		ENQUEUE_RENDER_COMMAND(TattooCompositeUnavailable)([State = RenderState, Item = MoveTemp(Payload.Item)](FRHICommandListImmediate&) mutable
		{
			State->EnqueueCompletion(MoveTemp(Item));
		});
		return;
	}

	LastSubmitSeconds = FPlatformTime::Seconds();
	bIdlePruned = false;
	ENQUEUE_RENDER_COMMAND(TattooComposite)([State = RenderState, Payload = MoveTemp(Payload)](FRHICommandListImmediate& RHICmdList) mutable
	{
		State->Execute(RHICmdList, Payload);
	});
}

void FCharacterTattooBuilderGPUCompositor::CancelBefore(int64 InRevision)
{
	Completions->CancelBefore(InRevision);
}

void FCharacterTattooBuilderGPUCompositor::Flush()
{
	check(IsInGameThread());
	ENQUEUE_RENDER_COMMAND(TattooCompositeFlush)([State = RenderState](FRHICommandListImmediate& RHICmdList)
	{
		State->Poll(RHICmdList, /*bInWait*/ true);
	});
	FlushRenderingCommands();
	Completions->Drain();
}

bool FCharacterTattooBuilderGPUCompositor::Tick(float InDeltaTime)
{
	if (RenderState->NumPending.load() > 0)
	{
		ENQUEUE_RENDER_COMMAND(TattooCompositePoll)([State = RenderState](FRHICommandListImmediate& RHICmdList)
		{
			State->Poll(RHICmdList, /*bInWait*/ false);
		});
	}
	else if (!bIdlePruned && LastSubmitSeconds > 0.0 && FPlatformTime::Seconds() - LastSubmitSeconds > UE::CharacterEditTools::Tattoo::Private::IdlePruneSeconds)
	{
		// No submits for a while: release what the last submit did not use (e.g. maps of an earlier resolution), once.
		bIdlePruned = true;
		ENQUEUE_RENDER_COMMAND(TattooCompositeIdlePrune)([State = RenderState](FRHICommandListImmediate& RHICmdList)
		{
			State->PruneIdle();
		});
	}
	return true;
}

void FCharacterTattooBuilderGPUCompositor::SetCollectStageTimings(bool bInCollect)
{
	bCollectStageTimings = bInCollect;
}

const FCharacterTattooBuilderStageTimings& FCharacterTattooBuilderGPUCompositor::GetLastStageTimings() const
{
	return Completions->LastStageTimings;
}

void FCharacterTattooBuilderGPUCompositor::ResetCaches()
{
	ENQUEUE_RENDER_COMMAND(TattooCompositeResetCaches)([State = RenderState](FRHICommandListImmediate& RHICmdList)
	{
		State->ResetAllCaches();
	});
}

FCharacterTattooBuilderGPUCompositor::FCacheStats FCharacterTattooBuilderGPUCompositor::GetCacheStats() const
{
	check(IsInGameThread());
	FCacheStats Stats;
	ENQUEUE_RENDER_COMMAND(TattooCompositeCacheStats)([State = RenderState, &Stats](FRHICommandListImmediate& RHICmdList)
	{
		TMap<const void*, TSet<int32>> Resolutions;
		for (const TPair<UE::CharacterEditTools::Tattoo::Private::FGPUCompositorRenderState::FCoverageKey, UE::CharacterEditTools::Tattoo::Private::FGPUCompositorRenderState::FCoverageEntry>& Pair : State->Coverage)
		{
			Resolutions.FindOrAdd(Pair.Key.Buffers).Add(Pair.Key.Resolution);
			Stats.LargestResolution = FMath::Max(Stats.LargestResolution, Pair.Key.Resolution);
		}
		Stats.CoverageMaps = State->Coverage.Num();
		for (const TPair<const void*, TSet<int32>>& Pair : Resolutions)
		{
			Stats.MaxResolutionsPerObject = FMath::Max(Stats.MaxResolutionsPerObject, Pair.Value.Num());
		}
		Stats.StampBuffers = State->PatchBuffers.Entries.Num() + State->OccluderBuffers.Entries.Num() + State->TriangleListBuffers.Entries.Num()
			+ State->GeometryVertexBuffers.Entries.Num() + State->GeometryIndexBuffers.Entries.Num();
		Stats.Histories = State->Histories.Num();
#if !UE_BUILD_SHIPPING
		Stats.FullSurfaces = State->Counters.FullSurfaces;
		Stats.DirtySurfaces = State->Counters.DirtySurfaces;
		Stats.SkippedSurfaces = State->Counters.SkippedSurfaces;
		Stats.ResolvedKPixels = State->Counters.ResolvedKPixels;
		Stats.AccumulatedKPixels = State->Counters.AccumulatedKPixels;
#endif
		Stats.BufferUploads = State->PatchBuffers.Uploads + State->OccluderBuffers.Uploads + State->TriangleListBuffers.Uploads
			+ State->GeometryVertexBuffers.Uploads + State->GeometryIndexBuffers.Uploads;
		Stats.BufferUploadBytes = State->PatchBuffers.UploadBytes + State->OccluderBuffers.UploadBytes + State->TriangleListBuffers.UploadBytes
			+ State->GeometryVertexBuffers.UploadBytes + State->GeometryIndexBuffers.UploadBytes;
	});
	FlushRenderingCommands();
	return Stats;
}
