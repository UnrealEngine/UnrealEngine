// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Picking/CharacterTattooBuilderGPUPicker.h"
#include "Tools/TattooBuilder/Picking/CharacterTattooBuilderCPUPicker.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "CachedGeometry.h"
#include "CharacterEditToolsLog.h"
#include "CoreGlobals.h"
#include "TattooBuilder/CharacterTattooBuilderPickPasses.h"
#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "Hash/CityHash.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "RHIGPUReadback.h"
#include "SkeletalRenderPublic.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderSkinSurface.h"
#include "Tools/TattooBuilder/Picking/CharacterTattooBuilderPickingInternal.h"

namespace UE::CharacterEditTools::Tattoo::GPUPicker::Private
{
	using namespace UE::CharacterEditTools::Tattoo::Picking;
	using UE::CharacterEditTools::Shaders::FTattooSkinRay;
	using UE::CharacterEditTools::Shaders::TattooSkinRaycastResultUints;

	static TAutoConsoleVariable<bool> CVarTattooPickUseSkinCache(
		TEXT("CharacterEditTools.TattooBuilder.GpuPickUseSkinCache"),
		true,
		TEXT("GPU skin picker: ray cast over the GPU skin cache positions when the component has them (else compute skinning)."),
		ECVF_RenderThreadSafe);

	/** Same correction as the GPU compositor (Vulkan timestamps are on the CPU timeline, converted twice). */
	static double GetTimestampScale()
	{
		static IConsoleVariable* Override = IConsoleManager::Get().FindConsoleVariable(TEXT("CharacterEditTools.TattooBuilder.GpuTimestampScale"));
		if (Override && Override->GetFloat() > 0.0f)
		{
			return Override->GetFloat();
		}
		return RHIGetInterfaceType() == ERHIInterfaceType::Vulkan ? 1.0e9 * FPlatformTime::GetSecondsPerCycle64() : 1.0;
	}

	/** Per-pose data of one surface for the render thread (immutable). */
	struct FPoseUpload
	{
		uint64 Key = 0;
		/** CPU pose data is unavailable for an active GPU-only deformation; use the skin cache or report a miss. */
		bool bRequiresSkinCache = false;
		/** Compute skinning: 3 float4 rows per mesh bone (ref-to-world, transposed 3x4). */
		TArray<FVector4f> BoneRows;
		/** No CPU skin data: reference positions in world space, 3 floats per vertex. */
		TArray<float> WorldPositions;
	};

	/** Static data of one surface for the render thread (immutable). */
	struct FSurfaceUpload
	{
		TSharedPtr<const FPickTopology> Topology;
		TSharedPtr<const FPickSkinBinding> Binding;
	};

	/** One surface of a request. */
	struct FRequestSurface
	{
		TSharedPtr<const FSurfaceUpload> Static;
		TSharedPtr<const FPoseUpload> Pose;
		/** Skin cache source (render thread reads it; deletion is ordered after this command). */
		const FSkeletalMeshObject* MeshObject = nullptr;
		FTransform ComponentToWorld;
	};

	struct FRequest
	{
		/** Internal submission order (latest wins). */
		uint64 Serial = 0;
		/** Pose key for the exact pose/frame this GPU request captures. */
		uint64 PoseKey = 0;
		/** Caller's request id (0 for PickNow). */
		uint64 RequestId = 0;
		FRay Ray;
		TArray<FRequestSurface> Surfaces;
		double SubmitSeconds = 0.0;
	};

	/** A finished request: per surface the raw result and the space its distance is in. */
	struct FCompletion
	{
		uint64 Serial = 0;
		uint64 PoseKey = 0;
		uint64 RequestId = 0;
		FRay Ray;
		TArray<uint32> Results;
		/** Per surface: positions were component-local (skin cache): the hit is mapped through ComponentToWorld. */
		TArray<bool> bLocal;
		TArray<FTransform> ComponentToWorld;
		double SubmitSeconds = 0.0;
		double DoneSeconds = 0.0;
		double RenderThreadMs = 0.0;
		double GpuMs = -1.0;
		/** Per surface: the positions came from the GPU skin cache. */
		int32 NumSkinCacheSurfaces = 0;
	};

	/** Render-thread state (buffers, readbacks in flight); the completions list is shared with the game thread. */
	struct FRenderState
	{
		struct FSurfaceBuffers
		{
			TWeakPtr<const FSurfaceUpload> Owner;
			TRefCountPtr<FRDGPooledBuffer> SurfaceIndices;
			TRefCountPtr<FRDGPooledBuffer> RenderIndices;
			TRefCountPtr<FRDGPooledBuffer> BindPositions;
			TRefCountPtr<FRDGPooledBuffer> BoneIndices;
			TRefCountPtr<FRDGPooledBuffer> BoneWeights;
			TRefCountPtr<FRDGPooledBuffer> Positions;
			uint64 PositionsKey = 0;
			/** Highest render vertex the surface reads (skin cache buffer size check); -1 when the surface is not bound. */
			int32 MaxRenderVertex = -1;
		};

		struct FInFlight
		{
			FCompletion Completion;
			TUniquePtr<FRHIGPUBufferReadback> Readback;
			FRenderQueryRHIRef BeginQuery;
			FRenderQueryRHIRef EndQuery;
			/** Skin cache SRVs the graph read (kept alive until the readback finished). */
			TArray<TRefCountPtr<FRHIShaderResourceView>> ExternalPositions;
		};

		TMap<const FSurfaceUpload*, FSurfaceBuffers> Buffers;
		TArray<FInFlight> InFlight;
		/**
		 * Readbacks and timestamp queries of finished requests, reused by the next ones (a pick per hover frame must not create RHI
		 * objects). A readback comes back only after it was read (IsReady, Lock/Unlock in Poll), queries after their results were read.
		 * Each list keeps at most MaxFree objects; the rest are released. Destroyed with the render state (render thread).
		 */
		static constexpr int32 MaxFree = 8;
		TArray<TUniquePtr<FRHIGPUBufferReadback>> FreeReadbacks;
		TArray<FRenderQueryRHIRef> FreeQueries;
		/** Readbacks and queries created so far (tests: GetNumReadbacksCreated / GetNumQueriesCreated). */
		std::atomic<uint64> NumReadbacksCreated{ 0 };
		std::atomic<uint64> NumQueriesCreated{ 0 };

		FRenderQueryRHIRef AllocateQuery()
		{
			if (!FreeQueries.IsEmpty())
			{
				return FreeQueries.Pop(EAllowShrinking::No);
			}
			++NumQueriesCreated;
			return RHICreateRenderQuery(RQT_AbsoluteTime);
		}

		TUniquePtr<FRHIGPUBufferReadback> AllocateReadback()
		{
			if (!FreeReadbacks.IsEmpty())
			{
				return FreeReadbacks.Pop(EAllowShrinking::No);
			}
			++NumReadbacksCreated;
			return MakeUnique<FRHIGPUBufferReadback>(TEXT("TattooPick.Readback"));
		}

		void Recycle(FInFlight& InOutEntry)
		{
			if (InOutEntry.Readback && FreeReadbacks.Num() < MaxFree)
			{
				FreeReadbacks.Add(MoveTemp(InOutEntry.Readback));
			}
			for (FRenderQueryRHIRef* Query : { &InOutEntry.BeginQuery, &InOutEntry.EndQuery })
			{
				if (*Query && FreeQueries.Num() < MaxFree)
				{
					FreeQueries.Add(MoveTemp(*Query));
				}
			}
			InOutEntry.Readback.Reset();
			InOutEntry.BeginQuery.SafeRelease();
			InOutEntry.EndQuery.SafeRelease();
		}
		/** Requests submitted by the game thread and not finished yet (game thread: latest-wins throttle, one in flight). */
		std::atomic<int32> NumOutstanding{ 0 };

		UE::FMutex CompletionMutex;
		TArray<FCompletion> Completions;

		template <typename T>
		static FRDGBufferRef Upload(FRDGBuilder& GraphBuilder, const TCHAR* InName, TConstArrayView<T> InData)
		{
			const int32 Num = FMath::Max(1, InData.Num());
			const FRDGBufferRef Buffer = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(T), Num), InName);
			if (InData.IsEmpty())
			{
				const T Zero{};
				GraphBuilder.QueueBufferUpload(Buffer, &Zero, sizeof(T), ERDGInitialDataFlags::None);
			}
			else
			{
				GraphBuilder.QueueBufferUpload(Buffer, InData.GetData(), InData.Num() * sizeof(T), ERDGInitialDataFlags::None);
			}
			return Buffer;
		}

		/** Positions (+ index buffer and space) of InSurface for this request. */
		bool PreparePositions(FRDGBuilder& GraphBuilder, const FRequestSurface& InSurface, FRDGBufferSRVRef& OutPositions,
			FRHIShaderResourceView*& OutExternalPositions, FRDGBufferSRVRef& OutIndices, bool& bOutLocal)
		{
			const FSurfaceUpload& Static = *InSurface.Static;
			const FPickTopology& Topology = *Static.Topology;
			FSurfaceBuffers& Entry = Buffers.FindOrAdd(&Static);
			if (Entry.Owner.Pin().Get() != &Static)
			{
				Entry = FSurfaceBuffers();
				Entry.Owner = InSurface.Static;
				Entry.SurfaceIndices = GraphBuilder.ConvertToExternalBuffer(Upload<int32>(GraphBuilder, TEXT("TattooPick.SurfaceIndices"), Topology.Indices));
				TArray<int32> RenderIndices;
				RenderIndices.Reserve(Topology.Indices.Num());
				for (const int32 Index : Topology.Indices)
				{
					RenderIndices.Add(Topology.RenderVertexIndices.IsValidIndex(Index) ? Topology.RenderVertexIndices[Index] : 0);
				}
				Entry.MaxRenderVertex = -1;
				if (Topology.RenderVertexIndices.Num() == Topology.NumVertices())
				{
					for (const int32 Render : Topology.RenderVertexIndices)
					{
						Entry.MaxRenderVertex = FMath::Max(Entry.MaxRenderVertex, Render);
					}
				}
				Entry.RenderIndices = GraphBuilder.ConvertToExternalBuffer(Upload<int32>(GraphBuilder, TEXT("TattooPick.RenderIndices"), RenderIndices));
				if (Static.Binding)
				{
					Entry.BindPositions = GraphBuilder.ConvertToExternalBuffer(Upload<float>(GraphBuilder, TEXT("TattooPick.BindPositions"),
						MakeArrayView(reinterpret_cast<const float*>(Static.Binding->BindPositions.GetData()), Static.Binding->BindPositions.Num() * 3)));
					Entry.BoneIndices = GraphBuilder.ConvertToExternalBuffer(Upload<uint32>(GraphBuilder, TEXT("TattooPick.BoneIndices"), Static.Binding->Bones));
					Entry.BoneWeights = GraphBuilder.ConvertToExternalBuffer(Upload<float>(GraphBuilder, TEXT("TattooPick.BoneWeights"), Static.Binding->Weights));
				}
				Entry.Positions = GraphBuilder.ConvertToExternalBuffer(GraphBuilder.CreateBuffer(
					FRDGBufferDesc::CreateBufferDesc(sizeof(float), FMath::Max(1, Topology.NumVertices() * 3)), TEXT("TattooPick.Positions")));
			}

			// 1. The renderer's skinned vertices (GPU skin cache, morphs included), LOD0 only, one buffer for every section; needs the
			// surface bound to the mesh's render order (runtime render binding). The skin cache's buffer is an RHI SRV RDG does not own: it
			// is bound as a plain SRV (AddTattooSkinRaycastPassExternal), never wrapped into an external RDG buffer (that crashed in
			// ~FRDGBuilder in the host's viewport). Any section without positions, a buffer of another layout or too small for the surface's
			// render vertices falls back to compute skinning for this request.
			if (InSurface.MeshObject && CVarTattooPickUseSkinCache.GetValueOnRenderThread() && InSurface.MeshObject->GetLOD() == 0
				&& Topology.RenderVertexIndices.Num() == Topology.NumVertices() && Entry.MaxRenderVertex >= 0)
			{
				FCachedGeometry Cached;
				if (InSurface.MeshObject->GetCachedGeometry(GraphBuilder, Cached) && Cached.LODIndex == 0 && !Cached.Sections.IsEmpty())
				{
					FRHIShaderResourceView* Shared = nullptr;
					FRDGBufferSRVRef SharedRDG = nullptr;
					bool bConsistent = true;
					for (const FCachedGeometry::Section& Section : Cached.Sections)
					{
						if (Section.RDGPositionBuffer)
						{
							bConsistent &= !Shared && (!SharedRDG || SharedRDG == Section.RDGPositionBuffer);
							SharedRDG = Section.RDGPositionBuffer;
						}
						else if (Section.PositionBuffer)
						{
							bConsistent &= !SharedRDG && (!Shared || Shared == Section.PositionBuffer);
							Shared = Section.PositionBuffer;
						}
						else
						{
							// A section without skinned positions this frame (disabled, not cached yet).
							bConsistent = false;
						}
						bConsistent &= Section.LODIndex == 0 && Entry.MaxRenderVertex < int32(Section.TotalVertexCount);
					}
					const uint64 NeededBytes = (uint64(Entry.MaxRenderVertex) + 1) * 3 * sizeof(float);
					if (bConsistent && SharedRDG && uint64(SharedRDG->Desc.Buffer->Desc.GetSize()) >= NeededBytes)
					{
						OutPositions = SharedRDG;
						OutIndices = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Entry.RenderIndices), PF_R32_UINT);
						bOutLocal = true;
						return true;
					}
					FRHIBuffer* const SharedBuffer = Shared ? Shared->GetBuffer() : nullptr;
					if (bConsistent && SharedBuffer && uint64(SharedBuffer->GetSize()) >= NeededBytes)
					{
						OutExternalPositions = Shared;
						OutIndices = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Entry.RenderIndices), PF_R32_UINT);
						bOutLocal = true;
						return true;
					}
				}
			}

			// CPU data cannot represent a GPU-only deformation. Without a skin-cache result, report no usable positions.
			if (InSurface.Pose && InSurface.Pose->bRequiresSkinCache)
			{
				return false;
			}

			// 2. Compute skinning of the bind-pose surface vertices (no morphs), or 3. the reference positions in world space.
			const FRDGBufferRef Positions = GraphBuilder.RegisterExternalBuffer(Entry.Positions);
			if (InSurface.Pose && InSurface.Pose->Key != Entry.PositionsKey)
			{
				if (Static.Binding && !InSurface.Pose->BoneRows.IsEmpty())
				{
					const FRDGBufferRef Bones = Upload<FVector4f>(GraphBuilder, TEXT("TattooPick.BoneMatrices"), InSurface.Pose->BoneRows);
					UE::CharacterEditTools::Shaders::AddTattooComputeSkinningPass(GraphBuilder,
						GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Entry.BindPositions), PF_R32_FLOAT),
						GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Entry.BoneIndices), PF_R32_UINT),
						GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Entry.BoneWeights), PF_R32_FLOAT), Static.Binding->NumInfluences,
						GraphBuilder.CreateSRV(Bones, PF_A32B32G32R32F), Topology.NumVertices(), GraphBuilder.CreateUAV(Positions, PF_R32_FLOAT));
				}
				else if (InSurface.Pose->WorldPositions.Num() == Topology.NumVertices() * 3)
				{
					const FRDGBufferRef Source = Upload<float>(GraphBuilder, TEXT("TattooPick.ReferencePositions"), InSurface.Pose->WorldPositions);
					AddCopyBufferPass(GraphBuilder, Positions, Source);
				}
				else
				{
					return false;
				}
				Entry.PositionsKey = InSurface.Pose->Key;
			}
			else if (Entry.PositionsKey == 0)
			{
				return false;
			}
			OutPositions = GraphBuilder.CreateSRV(Positions, PF_R32_FLOAT);
			OutIndices = GraphBuilder.CreateSRV(GraphBuilder.RegisterExternalBuffer(Entry.SurfaceIndices), PF_R32_UINT);
			bOutLocal = false;
			return true;
		}

		/** Render thread: builds and runs the graph of InRequest and queues its readback. */
		void Submit(FRHICommandListImmediate& RHICmdList, FRequest&& InRequest)
		{
			const double Start = FPlatformTime::Seconds();
			for (auto It = Buffers.CreateIterator(); It; ++It)
			{
				if (!It.Value().Owner.IsValid())
				{
					It.RemoveCurrent();
				}
			}
			FInFlight& Entry = InFlight.AddDefaulted_GetRef();
			Entry.Completion.Serial = InRequest.Serial;
			Entry.Completion.PoseKey = InRequest.PoseKey;
			Entry.Completion.RequestId = InRequest.RequestId;
			Entry.Completion.Ray = InRequest.Ray;
			Entry.Completion.SubmitSeconds = InRequest.SubmitSeconds;
			const int32 NumSurfaces = InRequest.Surfaces.Num();
			Entry.Completion.bLocal.Init(false, NumSurfaces);
			for (const FRequestSurface& Surface : InRequest.Surfaces)
			{
				Entry.Completion.ComponentToWorld.Add(Surface.ComponentToWorld);
			}
			if (GSupportsTimestampRenderQueries)
			{
				Entry.BeginQuery = AllocateQuery();
				Entry.EndQuery = AllocateQuery();
			}
			{
				FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("TattooSkinPick %llu", InRequest.RequestId));
				// Timestamps are passes of the graph, before the readback copy: a finished readback implies finished queries.
				auto AddTimestamp = [&GraphBuilder](FRHIRenderQuery* InQuery)
				{
					if (InQuery)
					{
						GraphBuilder.AddPass(RDG_EVENT_NAME("TattooPickTimestamp"), ERDGPassFlags::NeverCull, [InQuery](FRHICommandListImmediate& InRHICmdList)
						{
							InRHICmdList.EndRenderQuery(InQuery);
						});
					}
				};
				AddTimestamp(Entry.BeginQuery.GetReference());
				const FRDGBufferRef Combined = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), FMath::Max(1, NumSurfaces) * TattooSkinRaycastResultUints),
					TEXT("TattooPick.Results"));
				AddClearUAVPass(GraphBuilder, GraphBuilder.CreateUAV(Combined, PF_R32_UINT), 0xFFFFFFFFu);
				for (int32 SurfaceIndex = 0; SurfaceIndex < NumSurfaces; ++SurfaceIndex)
				{
					const FRequestSurface& Surface = InRequest.Surfaces[SurfaceIndex];
					FRDGBufferSRVRef Positions = nullptr;
					FRHIShaderResourceView* ExternalPositions = nullptr;
					FRDGBufferSRVRef Indices = nullptr;
					bool bLocal = false;
					if (!Surface.Static || !PreparePositions(GraphBuilder, Surface, Positions, ExternalPositions, Indices, bLocal))
					{
						continue;
					}
					FTattooSkinRay Ray;
					if (bLocal)
					{
						Ray.Origin = FVector3f(Surface.ComponentToWorld.InverseTransformPosition(InRequest.Ray.Origin));
						Ray.Direction = FVector3f(Surface.ComponentToWorld.InverseTransformVector(InRequest.Ray.Direction).GetSafeNormal());
						Entry.Completion.NumSkinCacheSurfaces++;
					}
					else
					{
						Ray.Origin = FVector3f(InRequest.Ray.Origin);
						Ray.Direction = FVector3f(InRequest.Ray.Direction);
					}
					Entry.Completion.bLocal[SurfaceIndex] = bLocal;
					const FRDGBufferRef Result = GraphBuilder.CreateBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), TattooSkinRaycastResultUints), TEXT("TattooPick.Result"));
					if (ExternalPositions)
					{
						Entry.ExternalPositions.Emplace(ExternalPositions);
						UE::CharacterEditTools::Shaders::AddTattooSkinRaycastPassExternal(GraphBuilder, ExternalPositions, Indices, Surface.Static->Topology->NumTriangles(), Ray,
							GraphBuilder.CreateUAV(Result, PF_R32_UINT));
					}
					else
					{
						UE::CharacterEditTools::Shaders::AddTattooSkinRaycastPass(GraphBuilder, Positions, Indices, Surface.Static->Topology->NumTriangles(), Ray,
							GraphBuilder.CreateUAV(Result, PF_R32_UINT));
					}
					AddCopyBufferPass(GraphBuilder, Combined, SurfaceIndex * TattooSkinRaycastResultUints * sizeof(uint32), Result, 0,
						TattooSkinRaycastResultUints * sizeof(uint32));
				}
				AddTimestamp(Entry.EndQuery.GetReference());
				Entry.Readback = AllocateReadback();
				AddEnqueueCopyPass(GraphBuilder, Entry.Readback.Get(), Combined, FMath::Max(1, NumSurfaces) * TattooSkinRaycastResultUints * sizeof(uint32));
				GraphBuilder.Execute();
			}
			Entry.Completion.Results.SetNum(NumSurfaces * TattooSkinRaycastResultUints);
			Entry.Completion.RenderThreadMs = (FPlatformTime::Seconds() - Start) * 1000.0;
		}

		/** Render thread: moves finished readbacks to the completions (bInWait: block on the GPU for every pending one). */
		void Poll(FRHICommandListImmediate& RHICmdList, bool bInWait)
		{
			int32 NumDone = 0;
			for (FInFlight& Entry : InFlight)
			{
				bool bReady = Entry.Readback->IsReady();
				if (!bReady && bInWait)
				{
					RHICmdList.SubmitAndBlockUntilGPUIdle();
					const double WaitStart = FPlatformTime::Seconds();
					while (!(bReady = Entry.Readback->IsReady()) && FPlatformTime::Seconds() - WaitStart < 10.0)
					{
						FPlatformProcess::SleepNoStats(0.0001f);
					}
				}
				if (!bReady)
				{
					break;
				}
				const int32 NumUints = Entry.Completion.Results.Num();
				if (NumUints > 0)
				{
					const uint32* const Data = static_cast<const uint32*>(Entry.Readback->Lock(NumUints * sizeof(uint32)));
					FMemory::Memcpy(Entry.Completion.Results.GetData(), Data, NumUints * sizeof(uint32));
					Entry.Readback->Unlock();
				}
				uint64 BeginMicros = 0;
				uint64 EndMicros = 0;
				if (Entry.BeginQuery && Entry.EndQuery && RHIGetRenderQueryResult(Entry.EndQuery, EndMicros, /*bWait*/ false)
					&& RHIGetRenderQueryResult(Entry.BeginQuery, BeginMicros, /*bWait*/ false) && EndMicros >= BeginMicros)
				{
					Entry.Completion.GpuMs = (EndMicros - BeginMicros) * GetTimestampScale() / 1000.0;
				}
				Entry.Completion.DoneSeconds = FPlatformTime::Seconds();
				{
					UE::TUniqueLock Lock(CompletionMutex);
					Completions.Add(MoveTemp(Entry.Completion));
				}
				Recycle(Entry);
				NumOutstanding--;
				++NumDone;
			}
			InFlight.RemoveAt(0, NumDone);
		}
	};

	/** Game-thread state of one surface. */
	struct FSurfaceState
	{
		FName Name;
		TWeakObjectPtr<USkinnedMeshComponent> Component;
		TStrongObjectPtr<const UCharacterTattooBuilderSurfaceData> Data;
		/** Asset and active weights the surface was bound to (a change requires a new binding). */
		TWeakObjectPtr<const USkinnedAsset> BoundAsset;
		const FSkinWeightVertexBuffer* BoundSkinWeights = nullptr;
		FName BoundPrimaryProfile = NAME_None;
		FName BoundSecondaryProfile = NAME_None;
		double BindingTriedSeconds = 0.0;
		TSharedPtr<const FSurfaceUpload> Static;
		TSharedPtr<const FPoseUpload> Pose;
		bool bBindingTried = false;
		bool bWarnedSkinCacheRequired = false;
		TMap<TWeakObjectPtr<const UMorphTarget>, TSharedPtr<const FPickMorphDeltas>> MorphCache;
		double LastPoseUpdateMs = 0.0;
	};
}

struct FCharacterTattooBuilderGPUPicker::FImpl
{
	TArray<UE::CharacterEditTools::Tattoo::GPUPicker::Private::FSurfaceState> Surfaces;
	TSharedRef<UE::CharacterEditTools::Tattoo::GPUPicker::Private::FRenderState> RenderState =
		MakeShared<UE::CharacterEditTools::Tattoo::GPUPicker::Private::FRenderState>();
	/** Newest finished result (hit already assembled). */
	FCharacterTattooBuilderSurfaceHit LatestHit;
	uint64 LatestRequestId = 0;
	uint64 LatestSerial = 0;
	uint64 NextSerial = 1;
	bool bHasLatest = false;
	uint64 PoseKey = 0;
	bool bPoseKeyHasFrameSensitiveGeometry = false;
	/** Pose key of LatestHit, captured when its request was submitted. */
	uint64 LatestPoseKey = 0;
	FCharacterTattooBuilderPickTimings Timings;
	/**
	 * CPU posed positions (through a CPU picker) for GetPosedPoint / GetPosedTriangle / PickLatestPose, started by the first such
	 * query. Refreshed once per Tick; queries read the newest published positions and never wait, except the first one after
	 * activation or SetSurfaces.
	 */
	mutable FCharacterTattooBuilderCPUPicker CpuPicker;
	mutable bool bCpuPositionsActive = false;
	mutable bool bCpuNeedsFirstPositions = false;
	/** PickNow calls (each one waits for the GPU), for the no-blocking-on-hover tests. */
	uint64 NumBlockingGPUWaits = 0;

	/** Starts the CPU positions on first use; waits only when nothing was published yet for the current surfaces. */
	void EnsureCpuPositions() const
	{
		if (!bCpuPositionsActive)
		{
			bCpuPositionsActive = true;
			CpuPicker.SetSurfaces(SourceSurfaces);
			bCpuNeedsFirstPositions = true;
		}
		if (bCpuNeedsFirstPositions)
		{
			bCpuNeedsFirstPositions = false;
			FCharacterTattooBuilderSurfaceHit Unused;
			// PickLatestPose waits for the first positions when none are published (CPU tasks only, no GPU work).
			CpuPicker.PickLatestPose(FRay(FVector::ZeroVector, FVector::XAxisVector, /*bDirectionIsNormalized*/ true), Unused);
		}
	}
	TArray<FCharacterTattooBuilderPickSurface> SourceSurfaces;
	/** Last request submitted from Pick (the same ray is not re-submitted while it is in flight). */
	uint64 LastSubmittedRequestId = 0;
	/** Newest interactive request not submitted yet (latest wins: at most one request is in flight). */
	bool bHasPending = false;
	uint64 PendingRequestId = 0;
	FRay PendingRay;
	double PendingSeconds = 0.0;

	/** Submits the pending request when nothing is in flight. */
	void SubmitPending()
	{
		if (bHasPending && RenderState->NumOutstanding.load() == 0)
		{
			bHasPending = false;
			// Latency counts from the request, not from the deferred submit.
			Submit(PendingRequestId, PendingRay, PendingSeconds);
		}
	}
	double LastSubmitSeconds = 0.0;

	/** Game thread: pose uploads of every surface whose pose key changed. */
	void UpdatePoses()
	{
		using namespace UE::CharacterEditTools::Tattoo::Picking;
		using namespace UE::CharacterEditTools::Tattoo::GPUPicker::Private;
		uint64 Combined = 0;
		bool bHasFrameSensitiveGeometry = false;
		for (FSurfaceState& State : Surfaces)
		{
			USkinnedMeshComponent* const Component = State.Component.Get();
			const FSkinWeightVertexBuffer* const SkinWeights = Component ? Component->GetSkinWeightBuffer(0) : nullptr;
			const FName PrimaryProfile = Component ? Component->GetCurrentSkinWeightProfileName(ESkinWeightProfileLayer::Primary) : NAME_None;
			const FName SecondaryProfile = Component ? Component->GetCurrentSkinWeightProfileName(ESkinWeightProfileLayer::Secondary) : NAME_None;
			if (State.bBindingTried && Component && (State.BoundAsset.Get() != Component->GetSkinnedAsset()
				|| State.BoundSkinWeights != SkinWeights || State.BoundPrimaryProfile != PrimaryProfile || State.BoundSecondaryProfile != SecondaryProfile))
			{
				// A mesh or active skin-weight buffer change invalidates the copied binding.
				State.bBindingTried = false;
				State.MorphCache.Reset();
				State.Pose.Reset();
			}
			if (State.bBindingTried && Component && !State.Static->Binding
				&& FPlatformTime::Seconds() - State.BindingTriedSeconds >= 1.0)
			{
				// Render data may become CPU-readable after the first attempt (for example when mesh compilation finishes).
				State.bBindingTried = false;
			}
			if (!State.bBindingTried && Component)
			{
				State.bBindingTried = true;
				State.BoundAsset = Component->GetSkinnedAsset();
				State.BoundSkinWeights = SkinWeights;
				State.BoundPrimaryProfile = PrimaryProfile;
				State.BoundSecondaryProfile = SecondaryProfile;
				State.BindingTriedSeconds = FPlatformTime::Seconds();
				FText Reason;
				TSharedPtr<FSurfaceUpload> Static = MakeShared<FSurfaceUpload>(*State.Static);
				if (State.Data)
				{
					Static->Topology = FPickTopology::BindToMesh(*Static->Topology, State.Data.Get(), Component, Reason);
				}
				Static->Binding = FPickSkinBinding::Create(Component, *Static->Topology, Reason);
				if (!Static->Binding && !Component->GetMeshObject())
				{
					WarnReferencePoseOnce(Component, State.Name, Reason);
				}
				State.Static = MoveTemp(Static);
			}
			const double Start = FPlatformTime::Seconds();
			uint64 Key = 1;
			const FTransform ComponentToWorld = Component ? Component->GetComponentTransform() : FTransform::Identity;
			if (Component)
			{
				// Include leader mapping and morph weights even when CPU skin data is unavailable, so skin-cache-only poses invalidate correctly.
				Key = FCharacterTattooBuilderPosedPositions::ComputePoseKey(Component);
			}
			Key = Key ? Key : 1;
			Combined = CityHash128to64(Uint128_64(Combined, Key));
			if (Component && Component->GetMeshDeformerInstanceForLOD(0))
			{
				// Deformer output can change without bone transforms or the component transform changing.
				Key = CityHash128to64(Uint128_64(Key, GFrameCounter));
				bHasFrameSensitiveGeometry = true;
			}
			Key = Key ? Key : 1;
			if (State.Pose && State.Pose->Key == Key)
			{
				continue;
			}
			TSharedPtr<FPoseUpload> Pose = MakeShared<FPoseUpload>();
			Pose->Key = Key;
			TArray<FMatrix44f> RefToLocals;
			FTransform Transform;
			TArray<FPickActiveMorph> Morphs;
			FText CaptureError;
			const bool bHasUnsupportedCPUDeformation = Component && GetUnsupportedCPUDeformationReason(Component, CaptureError);
			const bool bCapturedPose = Component && State.Static->Binding
				&& CapturePose(Component, *State.Static->Binding, State.MorphCache, RefToLocals, Transform, Morphs, &CaptureError);
			if (bCapturedPose)
			{
				const FMatrix44f ToWorld(Transform.ToMatrixWithScale());
				Pose->BoneRows.SetNumUninitialized(RefToLocals.Num() * 3);
				for (int32 Bone = 0; Bone < RefToLocals.Num(); ++Bone)
				{
					const FMatrix44f M = RefToLocals[Bone] * ToWorld;
					for (int32 Row = 0; Row < 3; ++Row)
					{
						Pose->BoneRows[Bone * 3 + Row] = FVector4f(M.M[0][Row], M.M[1][Row], M.M[2][Row], M.M[3][Row]);
					}
				}
			}
			else if (Component && (bHasUnsupportedCPUDeformation || (State.Static->Binding && !CaptureError.IsEmpty())))
			{
				// GPU-only deformations must come from the skin cache; a reference-pose fallback would misrepresent the visible mesh.
				Pose->bRequiresSkinCache = true;
				if (!State.bWarnedSkinCacheRequired)
				{
					UE_LOGF(LogCharacterEditTools, Warning, "Tattoo builder: surface '%ls' needs the GPU skin cache for picking: %ls",
						*State.Name.ToString(), *CaptureError.ToString());
					State.bWarnedSkinCacheRequired = true;
				}
			}
			else
			{
				const TArray<FVector3f>& Reference = State.Static->Topology->ReferencePositions;
				const FMatrix44f ToWorld(ComponentToWorld.ToMatrixWithScale());
				Pose->WorldPositions.SetNumUninitialized(Reference.Num() * 3);
				for (int32 Vertex = 0; Vertex < Reference.Num(); ++Vertex)
				{
					const FVector3f P(ToWorld.TransformPosition(Reference[Vertex]));
					Pose->WorldPositions[Vertex * 3] = P.X;
					Pose->WorldPositions[Vertex * 3 + 1] = P.Y;
					Pose->WorldPositions[Vertex * 3 + 2] = P.Z;
				}
			}
			State.Pose = MoveTemp(Pose);
			State.LastPoseUpdateMs = (FPlatformTime::Seconds() - Start) * 1000.0;
			Timings.PoseUpdateMs = State.LastPoseUpdateMs;
		}
		PoseKey = Combined;
		bPoseKeyHasFrameSensitiveGeometry = bHasFrameSensitiveGeometry;
	}

	/** Game thread: enqueues a ray cast of InRay under InRequestId. */
	uint64 Submit(uint64 InRequestId, const FRay& InRay, double InRequestSeconds = 0.0)
	{
		using namespace UE::CharacterEditTools::Tattoo::GPUPicker::Private;
		UpdatePoses();
		FRequest Request;
		Request.Serial = NextSerial++;
		Request.RequestId = InRequestId;
		Request.Ray = FRay(InRay.Origin, InRay.Direction.GetSafeNormal(), /*bDirectionIsNormalized*/ true);
		Request.SubmitSeconds = InRequestSeconds > 0.0 ? InRequestSeconds : FPlatformTime::Seconds();
		for (const FSurfaceState& State : Surfaces)
		{
			FRequestSurface& Surface = Request.Surfaces.AddDefaulted_GetRef();
			Surface.Static = State.Static;
			Surface.Pose = State.Pose;
			if (const USkinnedMeshComponent* Component = State.Component.Get())
			{
				Surface.MeshObject = Component->IsRegistered() ? Component->GetMeshObject() : nullptr;
				Surface.ComponentToWorld = Component->GetComponentTransform();
			}
		}
		Request.PoseKey = bPoseKeyHasFrameSensitiveGeometry
			? CityHash128to64(Uint128_64(PoseKey, GFrameCounter))
			: PoseKey;
		LastSubmittedRequestId = InRequestId;
		LastSubmitSeconds = Request.SubmitSeconds;
		RenderState->NumOutstanding++;
		ENQUEUE_RENDER_COMMAND(TattooSkinPick)([State = RenderState, Request = MoveTemp(Request)](FRHICommandListImmediate& RHICmdList) mutable
		{
			State->Submit(RHICmdList, MoveTemp(Request));
		});
		return NextSerial - 1;
	}

	/** Game thread: polls the readbacks (render command) and takes the finished results. True when a newer result arrived. */
	bool Collect(bool bInWait)
	{
		using namespace UE::CharacterEditTools::Tattoo::GPUPicker::Private;
		ENQUEUE_RENDER_COMMAND(TattooSkinPickPoll)([State = RenderState, bInWait](FRHICommandListImmediate& RHICmdList)
		{
			State->Poll(RHICmdList, bInWait);
		});
		if (bInWait)
		{
			FlushRenderingCommands();
		}
		TArray<FCompletion> Done;
		{
			UE::TUniqueLock Lock(RenderState->CompletionMutex);
			Done = MoveTemp(RenderState->Completions);
			RenderState->Completions.Reset();
		}
		bool bNewer = false;
		for (const FCompletion& Completion : Done)
		{
			if (Completion.Serial < LatestSerial)
			{
				continue;
			}
			LatestHit = MakeHit(Completion);
			LatestPoseKey = Completion.PoseKey;
			LatestRequestId = Completion.RequestId;
			LatestSerial = Completion.Serial;
			bHasLatest = true;
			bNewer = true;
			Timings.RenderThreadMs = Completion.RenderThreadMs;
			Timings.GpuMs = FMath::Max(0.0, Completion.GpuMs);
			Timings.LatencyMs = (FMath::Max(Completion.DoneSeconds, FPlatformTime::Seconds()) - Completion.SubmitSeconds) * 1000.0;
			LastSkinCacheSurfaces = Completion.NumSkinCacheSurfaces;
		}
		return bNewer;
	}

	/** Nearest hit of a completion (tie: earlier surface). */
	FCharacterTattooBuilderSurfaceHit MakeHit(const UE::CharacterEditTools::Tattoo::GPUPicker::Private::FCompletion& InCompletion) const
	{
		using namespace UE::CharacterEditTools::Tattoo::GPUPicker::Private;
		FCharacterTattooBuilderSurfaceHit Best;
		double BestDistance = TNumericLimits<double>::Max();
		const FRay& Ray = InCompletion.Ray;
		for (int32 SurfaceIndex = 0; SurfaceIndex < Surfaces.Num() && SurfaceIndex * TattooSkinRaycastResultUints < InCompletion.Results.Num(); ++SurfaceIndex)
		{
			const uint32* const Result = InCompletion.Results.GetData() + SurfaceIndex * TattooSkinRaycastResultUints;
			const FSurfaceState& State = Surfaces[SurfaceIndex];
			const UE::CharacterEditTools::Tattoo::Picking::FPickTopology& Topology = *State.Static->Topology;
			// Unsigned compare: rejects the miss marker and any corrupt index >= 2^31; non-finite distances too.
			if (Result[1] >= static_cast<uint32>(Topology.NumTriangles()) || !FMath::IsFinite(FMath::AsFloat(Result[0])))
			{
				continue;
			}
			const int32 Triangle = static_cast<int32>(Result[1]);
			const double LocalDistance = static_cast<double>(FMath::AsFloat(Result[0]));
			FVector WorldPosition;
			if (InCompletion.bLocal[SurfaceIndex])
			{
				const FTransform& ToWorld = InCompletion.ComponentToWorld[SurfaceIndex];
				const FVector LocalOrigin = ToWorld.InverseTransformPosition(Ray.Origin);
				const FVector LocalDirection = ToWorld.InverseTransformVector(Ray.Direction).GetSafeNormal();
				WorldPosition = ToWorld.TransformPosition(LocalOrigin + LocalDirection * LocalDistance);
			}
			else
			{
				WorldPosition = Ray.Origin + Ray.Direction * LocalDistance;
			}
			const double Distance = FVector::DotProduct(WorldPosition - Ray.Origin, Ray.Direction);
			if (!(Distance < BestDistance))
			{
				continue;
			}
			BestDistance = Distance;
			const double U = static_cast<double>(FMath::AsFloat(Result[2]));
			const double V = static_cast<double>(FMath::AsFloat(Result[3]));
			// The raycast returns the face normal in the position buffer's space so posed geometry and scale are reflected.
			const FTransform ToWorld = InCompletion.ComponentToWorld.IsValidIndex(SurfaceIndex) ? InCompletion.ComponentToWorld[SurfaceIndex] : FTransform::Identity;
			const bool bPosed = (State.Pose && !State.Pose->BoneRows.IsEmpty()) || InCompletion.bLocal[SurfaceIndex];
			Best = UE::CharacterEditTools::Tattoo::Picking::MakeHit(State.Name, Topology, Topology.ReferencePositions, bPosed, Triangle, U, V, FRay(ToWorld.InverseTransformPosition(Ray.Origin),
				ToWorld.InverseTransformVector(Ray.Direction).GetSafeNormal(), true));
			FVector WorldNormal(FMath::AsFloat(Result[4]), FMath::AsFloat(Result[5]), FMath::AsFloat(Result[6]));
			if (InCompletion.bLocal[SurfaceIndex])
			{
				const FVector Scale = ToWorld.GetScale3D();
				const FVector InverseScaledNormal(
					FMath::IsNearlyZero(Scale.X) ? 0.0 : WorldNormal.X / Scale.X,
					FMath::IsNearlyZero(Scale.Y) ? 0.0 : WorldNormal.Y / Scale.Y,
					FMath::IsNearlyZero(Scale.Z) ? 0.0 : WorldNormal.Z / Scale.Z);
				WorldNormal = ToWorld.TransformVectorNoScale(InverseScaledNormal);
			}
			WorldNormal = WorldNormal.GetSafeNormal();
			if (FVector::DotProduct(WorldNormal, Ray.Direction) > 0.0)
			{
				WorldNormal *= -1.0;
			}
			Best.WorldNormal = WorldNormal;
			Best.WorldPosition = WorldPosition;
			Best.Distance = Distance;
		}
		return Best;
	}

	int32 LastSkinCacheSurfaces = 0;
};

FCharacterTattooBuilderGPUPicker::FCharacterTattooBuilderGPUPicker()
	: Impl(MakePimpl<FImpl>())
{
}

FCharacterTattooBuilderGPUPicker::~FCharacterTattooBuilderGPUPicker()
{
	// Render-thread state is shared with the enqueued commands; release it there.
	ENQUEUE_RENDER_COMMAND(TattooSkinPickRelease)([State = Impl->RenderState](FRHICommandListImmediate&)
	{
	});
}

bool FCharacterTattooBuilderGPUPicker::IsAvailable()
{
	return UE::CharacterEditTools::Shaders::IsTattooPickShadersAvailable();
}

ECharacterTattooBuilderBackend FCharacterTattooBuilderGPUPicker::GetBackend() const
{
	return ECharacterTattooBuilderBackend::GPU;
}

void FCharacterTattooBuilderGPUPicker::SetSurfaces(TConstArrayView<FCharacterTattooBuilderPickSurface> InSurfaces)
{
	using namespace UE::CharacterEditTools::Tattoo::Picking;
	using namespace UE::CharacterEditTools::Tattoo::GPUPicker::Private;
	check(IsInGameThread());
	Impl->Surfaces.Reset();
	for (const FCharacterTattooBuilderPickSurface& Source : InSurfaces)
	{
		if (!Source.Data)
		{
			continue;
		}
		FText Error;
		const TConstArrayView<FVector3d> BindPositions = Source.BindPose ? TConstArrayView<FVector3d>(Source.BindPose->Positions) : TConstArrayView<FVector3d>();
		TSharedPtr<const FPickTopology> Topology = FPickTopology::Create(Source.Data.Get(), BindPositions, Error);
		if (!Topology)
		{
			UE_LOGF(LogCharacterEditTools, Warning, "Tattoo builder: surface '%ls' can't be picked: %ls", *Source.Surface.ToString(), *Error.ToString());
			continue;
		}
		FSurfaceState& State = Impl->Surfaces.AddDefaulted_GetRef();
		State.Name = Source.Surface;
		State.Component = Source.Component;
		State.Data = Source.Data;
		TSharedPtr<FSurfaceUpload> Static = MakeShared<FSurfaceUpload>();
		Static->Topology = MoveTemp(Topology);
		State.Static = MoveTemp(Static);
	}
	// Kept for the CPU positions, which are only started by the first query that needs them.
	Impl->SourceSurfaces = InSurfaces;
	if (Impl->bCpuPositionsActive)
	{
		Impl->CpuPicker.SetSurfaces(Impl->SourceSurfaces);
		Impl->bCpuNeedsFirstPositions = true;
	}
	Impl->bHasLatest = false;
	Impl->bHasPending = false;
	Impl->PoseKey = 0;
	Impl->bPoseKeyHasFrameSensitiveGeometry = false;
	Impl->LatestPoseKey = 0;
	Impl->LatestRequestId = 0;
	Impl->LatestSerial = Impl->NextSerial;
	Impl->LatestHit = FCharacterTattooBuilderSurfaceHit();
}

void FCharacterTattooBuilderGPUPicker::Tick()
{
	Impl->Collect(/*bInWait*/ false);
	Impl->SubmitPending();
	if (Impl->bCpuPositionsActive)
	{
		Impl->CpuPicker.Tick();
	}
}

bool FCharacterTattooBuilderGPUPicker::Pick(uint64 InRequestId, const FRay& InRay, FCharacterTattooBuilderSurfaceHit& OutHit, uint64& OutResultRequestId)
{
	const double Start = FPlatformTime::Seconds();
	if (InRequestId != Impl->LastSubmittedRequestId && (!Impl->bHasPending || InRequestId != Impl->PendingRequestId))
	{
		// Latest wins: replaces any request that has not been submitted yet.
		Impl->bHasPending = true;
		Impl->PendingRequestId = InRequestId;
		Impl->PendingRay = InRay;
		Impl->PendingSeconds = FPlatformTime::Seconds();
	}
	Impl->Collect(/*bInWait*/ false);
	Impl->SubmitPending();
	Impl->Timings.GameThreadMs = (FPlatformTime::Seconds() - Start) * 1000.0;
	Impl->Timings.PoseKey = GetPoseKey();
	if (!Impl->bHasLatest)
	{
		OutHit = FCharacterTattooBuilderSurfaceHit();
		OutResultRequestId = 0;
		return false;
	}
	OutHit = Impl->LatestHit;
	OutResultRequestId = Impl->LatestRequestId;
	return true;
}

FCharacterTattooBuilderSurfaceHit FCharacterTattooBuilderGPUPicker::PickNow(const FRay& InRay)
{
	Impl->bHasPending = false;
	const double Start = FPlatformTime::Seconds();
	const uint64 Serial = Impl->Submit(/*InRequestId*/ 0, InRay);
	Impl->LastSubmittedRequestId = 0;
	++Impl->NumBlockingGPUWaits;
	Impl->Collect(/*bInWait*/ true);
	Impl->Timings.GameThreadMs = (FPlatformTime::Seconds() - Start) * 1000.0;
	Impl->Timings.LatencyMs = Impl->Timings.GameThreadMs;
	Impl->Timings.PoseKey = GetPoseKey();
	return Impl->bHasLatest && Impl->LatestSerial == Serial ? Impl->LatestHit : FCharacterTattooBuilderSurfaceHit();
}

bool FCharacterTattooBuilderGPUPicker::PickLatestPose(const FRay& InRay, FCharacterTattooBuilderSurfaceHit& OutHit)
{
	Impl->EnsureCpuPositions();
	return Impl->CpuPicker.PickLatestPose(InRay, OutHit);
}

bool FCharacterTattooBuilderGPUPicker::GetPosedPoint(const FPosedPointQuery& InQuery, FPosedPoint& OutPoint) const
{
	// No flush per query (the ghost preview asks per patch corner, the gizmo and selection points per frame).
	Impl->EnsureCpuPositions();
	return Impl->CpuPicker.GetPosedPoint(InQuery, OutPoint);
}

bool FCharacterTattooBuilderGPUPicker::GetPosedTriangle(FName InSurface, int32 InTriangle, TStaticArray<FVector, 3>& OutCorners) const
{
	Impl->EnsureCpuPositions();
	return Impl->CpuPicker.GetPosedTriangle(InSurface, InTriangle, OutCorners);
}

uint64 FCharacterTattooBuilderGPUPicker::GetPoseKey() const
{
	return Impl->LatestPoseKey;
}

FCharacterTattooBuilderPickTimings FCharacterTattooBuilderGPUPicker::GetLastTimings() const
{
	return Impl->Timings;
}

uint64 FCharacterTattooBuilderGPUPicker::GetNumBlockingGPUWaits() const
{
	return Impl->NumBlockingGPUWaits;
}

uint64 FCharacterTattooBuilderGPUPicker::GetNumReadbacksCreated() const
{
	return Impl->RenderState->NumReadbacksCreated.load();
}

uint64 FCharacterTattooBuilderGPUPicker::GetNumQueriesCreated() const
{
	return Impl->RenderState->NumQueriesCreated.load();
}
