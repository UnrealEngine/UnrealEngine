// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraRendererDecals.h"

#include "NiagaraComputeExecutionContext.h"
#include "NiagaraDataSet.h"
#include "NiagaraDecalInstancesShader.h"
#include "NiagaraDecalRendererProperties.h"
#include "NiagaraEmitter.h"
#include "NiagaraGpuComputeDispatchInterface.h"
#include "NiagaraGPUInstanceCountManager.h"
#include "NiagaraSceneProxy.h"
#include "NiagaraSystemInstance.h"

#include "Async/Async.h"
#include "Components/LineBatchComponent.h"
#include "Decals/DecalDesc.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GPUSceneWriter.h"
#include "Misc/AutomationTest.h"
#include "PrimitiveSceneDesc.h"
#include "PrimitiveSceneInfoData.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RenderingThread.h"
#include "RHIUtilities.h"
#include "SceneInterface.h"
#include "SceneProxies/DecalSceneProxy.h"
#include "StateStream/StateStreamPrimitiveUtils.h"

namespace NiagaraRendererDecalsLocal
{
	static bool GRendererEnabled = true;
	static FAutoConsoleVariableRef CVarRendererEnabled(
		TEXT("fx.Niagara.DecalRenderer.Enabled"),
		GRendererEnabled,
		TEXT("If == 0, Niagara Decal Renderers are disabled."),
		ECVF_Default
	);

	static int32 GShrinkDelayUpdates = 120;
	static FAutoConsoleVariableRef CVarShrinkDelayUpdates(
		TEXT("fx.Niagara.DecalRenderer.ShrinkDelayUpdates"),
		GShrinkDelayUpdates,
		TEXT("Number of consecutive updates the decal count must stay far below the decal primitive capacity before the primitive is re-added with a smaller capacity."),
		ECVF_Default
	);

	static int32 GMaxSortOrderPrimitives = 16;
	static FAutoConsoleVariableRef CVarMaxSortOrderPrimitives(
		TEXT("fx.Niagara.DecalRenderer.MaxSortOrderPrimitives"),
		GMaxSortOrderPrimitives,
		TEXT("Maximum number of decal primitives of a CPU emitter whose sort order is bound per particle, one per distinct sort order. The particles of any further sort orders share the last primitive."),
		ECVF_Default
	);

	/** Capacity granularity of the decal primitive, and the smallest capacity. */
	static constexpr int32 CapacityAlignment = 64;

	/** Settings shared by every decal of the primitive. A change re-adds the primitive. */
	struct FDecalPrimitiveSettings
	{
		UMaterialInterface* Material = nullptr;
		int32 SortOrder = 0;
		bool bDrawInGame = false;
		bool bDrawInEditor = false;
		bool bCPUBuiltInstances = false;

		bool operator==(FDecalPrimitiveSettings const& InOther) const
		{
			return Material == InOther.Material
				&& SortOrder == InOther.SortOrder
				&& bDrawInGame == InOther.bDrawInGame
				&& bDrawInEditor == InOther.bDrawInEditor
				&& bCPUBuiltInstances == InOther.bCPUBuiltInstances;
		}
	};

	/** Moves CPU-built instances from relative to InInstanceOrigin to relative to InPrimitiveOrigin (world positions, the primitive transform is a translation). */
	static void RebaseCpuInstances(TArray<FDecalInstance>& InOutInstances, FVector const& InInstanceOrigin, FVector const& InPrimitiveOrigin)
	{
		// The offset is formed in doubles, world positions lose precision in the float instance transforms.
		const FVector3f Offset = FVector3f(InInstanceOrigin - InPrimitiveOrigin);
		for (FDecalInstance& Instance : InOutInstances)
		{
			Instance.LocalToPrimitive.SetOrigin(Instance.LocalToPrimitive.GetOrigin() + Offset);
		}
	}

	/** A decal primitive of one emitter. Game thread object, deleted on the render thread after its removal. */
	class FDecalPrimitive
	{
	public:
		/** Adds the primitive. InInstances are the CPU-built instances (relative to the world position InInstanceOrigin), else InCapacity GPU-only slots. */
		FDecalPrimitive(FSceneInterface& InScene, UObject* InOwnerComponent, FDecalPrimitiveSettings const& InSettings, const int32 InCapacity, FBox const& InWorldBounds, TArray<FDecalInstance>&& InInstances, FVector const& InInstanceOrigin)
			: Scene(&InScene)
			, Settings(InSettings)
			, Capacity(InCapacity)
		{
			// Translation only, fixed for the life of the primitive. GPU-only instances are written in world space, relative
			// to the primitive's tile (PositionHigh), CPU-built ones relative to this transform.
			PrimitiveToWorld = FTransform(InWorldBounds.GetCenter());

			FDecalDesc DecalDesc;
			DecalDesc.DecalMaterial = Settings.Material;
			DecalDesc.SortOrder = Settings.SortOrder;
			DecalDesc.bDrawInGame = Settings.bDrawInGame;
			DecalDesc.bDrawInEditor = Settings.bDrawInEditor;
			DecalDesc.bShouldFade = false;
			DecalDesc.OwnerObject = InOwnerComponent;

			FDecalPrimitiveSceneProxyDesc ProxyDesc;
			FDecalSceneProxy::InitProxyDesc(DecalDesc, ProxyDesc);
			if (Settings.bCPUBuiltInstances)
			{
				RebaseCpuInstances(InInstances, InInstanceOrigin, PrimitiveToWorld.GetLocation());
				ProxyDesc.Instances = InInstances;
			}
			else
			{
				ProxyDesc.NumGPUInstances = Capacity;
			}
			ProxyDesc.Scene = &InScene;
			ProxyDesc.World = InScene.GetWorld();
			ProxyDesc.FeatureLevel = InScene.GetFeatureLevel();
			ProxyDesc.Component = InOwnerComponent;
			ProxyDesc.Owner = InOwnerComponent ? InOwnerComponent->GetTypedOuter<AActor>() : nullptr;
			ProxyDesc.ComponentId = SceneData.PrimitiveSceneId;
			// Hidden and show-only lists name the Niagara component, its decals follow it.
			if (const UPrimitiveComponent* OwnerPrimitive = Cast<UPrimitiveComponent>(InOwnerComponent))
			{
				ProxyDesc.VisibilityOwnerComponentId = OwnerPrimitive->GetPrimitiveSceneId();
			}

			FDecalSceneProxy* SceneProxy = new FDecalSceneProxy(ProxyDesc, DecalDesc);
			SceneData.SceneProxy = SceneProxy;

			SetBounds(InWorldBounds);
			SceneDesc.ProxyDesc = nullptr;
			SceneDesc.PrimitiveComponentInterface = nullptr;
			SceneDesc.PrimitiveSceneData = &SceneData;
			SceneDesc.SceneProxy = SceneProxy;
			SceneDesc.PrimitiveUObject = InOwnerComponent;
			SceneDesc.bRecreateProxyOnUpdateTransform = false;
			SceneDesc.Mobility = EComponentMobility::Movable;
			SceneDesc.RenderMatrix = PrimitiveToWorld.ToMatrixWithScale();
			SceneDesc.AttachmentRootPosition = PrimitiveToWorld.GetLocation();
			SceneDesc.World = InScene.GetWorld();
			SceneDesc.SourceTypeId = UE::StateStream::GetSourceTypeId<FDecalPrimitive>();

			UE::StateStream::Primitive::CreateSceneProxy(InScene.GetWorld(), &SceneDesc);
		}

		/** Removes the primitive from the scene and deletes it on the render thread. Game thread or a concurrent render state task. */
		static void Release(TUniquePtr<FDecalPrimitive>&& InPrimitive)
		{
			if (!InPrimitive)
			{
				return;
			}

			FDecalPrimitive* RawPrimitive = InPrimitive.Release();
			if (!IsInGameThread() && IsInAnyRenderingThread())
			{
				// The scene interface is not called from the render thread, remove on the game thread.
				AsyncTask(ENamedThreads::GameThread, [RawPrimitive]()
				{
					Release(TUniquePtr<FDecalPrimitive>(RawPrimitive));
				});
				return;
			}

			if (RawPrimitive->SceneData.SceneProxy)
			{
				UE::StateStream::Primitive::ReleaseSceneProxy(&RawPrimitive->SceneDesc);
			}
			RawPrimitive->Scene->ReleasePrimitive(&RawPrimitive->SceneDesc);
			// After the remove command queued above, which takes the primitive out at the next scene update (every render starts with one):
			// nothing reads its scene data before then, whichever tick the entity's release lands in.
			ENQUEUE_RENDER_COMMAND(FDeleteNiagaraDecalPrimitive)(
				[RawPrimitive](FRHICommandListBase&)
				{
					delete RawPrimitive;
				});
		}

		/** Updates the bounds with slack, so most frames need no transform update. */
		void UpdateBounds(FBox const& InWorldBounds)
		{
			const bool bOutside = !CurrentWorldBounds.IsInsideOrOn(InWorldBounds);
			const bool bTooLarge = CurrentWorldBounds.GetVolume() > 64.0 * FMath::Max(InWorldBounds.GetVolume(), 1.0);
			if (!bOutside && !bTooLarge)
			{
				return;
			}

			TRACE_CPUPROFILER_EVENT_SCOPE(NiagaraDecals::UpdatePrimitiveBounds);
			SetBounds(InWorldBounds);
			UE::StateStream::Primitive::UpdatePrimitiveTransform(*Scene, &SceneDesc);
		}

		void WriteGPUInstances(FGPUSceneWriteDelegate&& InWriter)
		{
			check(!Settings.bCPUBuiltInstances);
			// Runs at the first scene update after this write, as Main's update queue ran it. The emitter's compute context it reads outlives
			// it: a deleted emitter's context is only deleted once the next scene render ends (FNiagaraGpuComputeDispatchInterface::DeleteAfterSceneRender).
			UE::StateStream::Primitive::UpdateComputeInstances(SceneData, MoveTemp(InWriter));
		}

		void UpdateCPUBuiltInstances(TArray<FDecalInstance>&& InInstances)
		{
			check(Settings.bCPUBuiltInstances && InInstances.Num() == Capacity);
			FDecalSceneProxy::UpdateInstances(*Scene, SceneDesc, 0, MoveTemp(InInstances));
		}

		FSceneInterface* GetScene() const { return Scene; }
		FDecalPrimitiveSettings const& GetSettings() const { return Settings; }
		int32 GetCapacity() const { return Capacity; }
		FTransform const& GetPrimitiveToWorld() const { return PrimitiveToWorld; }

		/** Updates since the decal count was last close to the capacity. */
		int32 NumUpdatesBelowCapacity = 0;

		/** Consecutive updates without a decal of the sort order of the primitive. */
		int32 NumEmptyUpdates = 0;

	private:
		void SetBounds(FBox const& InWorldBounds)
		{
			// Slack on growth, decals moving outwards do not update the transform every frame.
			const FBox WorldBounds = InWorldBounds.ExpandBy(InWorldBounds.GetExtent() * 0.25 + FVector(1.0));
			CurrentWorldBounds = WorldBounds;
			SceneDesc.Bounds = FBoxSphereBounds(WorldBounds);
			SceneDesc.LocalBounds = FBoxSphereBounds(WorldBounds.ShiftBy(-PrimitiveToWorld.GetLocation()));
		}

		FSceneInterface* Scene = nullptr;
		FDecalPrimitiveSettings Settings;
		int32 Capacity = 0;
		FTransform PrimitiveToWorld = FTransform::Identity;
		FBox CurrentWorldBounds = FBox(ForceInit);
		FPrimitiveSceneInfoData SceneData;
		FPrimitiveSceneDesc SceneDesc;
	};

	/** Adds the instance writer pass for one write of the decal primitive's GPU-only instances. */
	static void AddWriteDecalInstancesPass(FRDGBuilder& GraphBuilder, FGPUSceneWriteDelegateParams const& InParams, FNiagaraDecalInstancesCS::FParameters* InOutParameters)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(NiagaraDecals::AddWriteDecalInstancesPass);
#if ENABLE_SCENE_DATA_DX11_UB_ERROR_WORKAROUND
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		InOutParameters->GPUSceneWriterParameters = InParams.GPUWriteParams;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
#else
		InOutParameters->GPUSceneWriterUB = InParams.GPUSceneWriterUB;
#endif
		InOutParameters->PrimitiveId = InParams.PersistentPrimitiveId;
		InOutParameters->InstanceSceneDataOffset = InParams.InstanceSceneDataOffset;
		InOutParameters->PackedInstanceSceneDataFlags = InParams.PackedInstanceSceneDataFlags;

		InOutParameters->ParticleCountBuffer = InOutParameters->ParticleCountBuffer ? InOutParameters->ParticleCountBuffer : FNiagaraRenderer::GetDummyUIntBuffer();
		InOutParameters->ParticleFloatData = InOutParameters->ParticleFloatData ? InOutParameters->ParticleFloatData : FNiagaraRenderer::GetDummyFloatBuffer();
		InOutParameters->ParticleHalfData = InOutParameters->ParticleHalfData ? InOutParameters->ParticleHalfData : FNiagaraRenderer::GetDummyHalfBuffer();
		InOutParameters->ParticleIntData = InOutParameters->ParticleIntData ? InOutParameters->ParticleIntData : FNiagaraRenderer::GetDummyIntBuffer();
		InOutParameters->ParticleIDToIndexTable = InOutParameters->ParticleIDToIndexTable ? InOutParameters->ParticleIDToIndexTable : FNiagaraRenderer::GetDummyIntBuffer();

		TShaderMapRef<FNiagaraDecalInstancesCS> ComputeShader(GetGlobalShaderMap(GMaxRHIShaderPlatform));
		FComputeShaderUtils::AddPass(
			GraphBuilder,
			RDG_EVENT_NAME("NiagaraDecalInstances (%u)", InOutParameters->NumInstances),
			ERDGPassFlags::Compute | ERDGPassFlags::NeverCull,
			ComputeShader,
			InOutParameters,
			FComputeShaderUtils::GetGroupCountWrapped(InOutParameters->NumInstances, FNiagaraDecalInstancesCS::ThreadGroupSize));
	}

	static int32 AlignCapacity(const int32 InNumDecals)
	{
		return FMath::Max(CapacityAlignment, Align(InNumDecals + InNumDecals / 2, CapacityAlignment));
	}

	static void SetLayoutOffsets(FNiagaraDecalInstancesCS::FParameters& OutParameters, FNiagaraRendererLayout const& InLayout)
	{
		const TConstArrayView<FNiagaraRendererVariableInfo> VFVariables = InLayout.GetVFVariables_RenderThread();
		OutParameters.PositionComponentOffset = VFVariables[ENiagaraDecalVFLayout::Position].GetGPUOffset();
		OutParameters.OrientationComponentOffset = VFVariables[ENiagaraDecalVFLayout::Orientation].GetGPUOffset();
		OutParameters.SizeComponentOffset = VFVariables[ENiagaraDecalVFLayout::Size].GetGPUOffset();
		OutParameters.ColorComponentOffset = VFVariables[ENiagaraDecalVFLayout::Color].GetGPUOffset();
		OutParameters.FadeComponentOffset = VFVariables[ENiagaraDecalVFLayout::Fade].GetGPUOffset();
	}

	static int32 GetParticleIntOffset(FNiagaraDataSet const& InDataSet, FNiagaraVariableAttributeBinding const& InBinding)
	{
		if (InBinding.CanBindToHostParameterMap())
		{
			return INDEX_NONE;
		}

		int32 FloatOffset = INDEX_NONE;
		int32 IntOffset = INDEX_NONE;
		int32 HalfOffset = INDEX_NONE;
		InDataSet.GetVariableComponentOffsets(InBinding.GetDataSetBindableVariable(), FloatOffset, IntOffset, HalfOffset);
		return IntOffset;
	}

	/** A run of the sorted decals of an emitter, drawn by one primitive. */
	struct FSortOrderRange
	{
		int32 SortOrder = 0;
		int32 Offset = 0;
		int32 Count = 0;
	};

	/** One range per distinct value of the ascending InSortedValues. The last of InMaxRanges ranges takes every remaining value. */
	static void BuildSortOrderRanges(TConstArrayView<int32> InSortedValues, const int32 InMaxRanges, TArray<FSortOrderRange>& OutRanges)
	{
		OutRanges.Reset();
		const int32 MaxRanges = FMath::Max(InMaxRanges, 1);
		for (int32 Index = 0; Index < InSortedValues.Num(); ++Index)
		{
			const int32 SortOrder = InSortedValues[Index];
			if (OutRanges.Num() > 0 && (OutRanges.Last().SortOrder == SortOrder || OutRanges.Num() == MaxRanges))
			{
				++OutRanges.Last().Count;
				continue;
			}

			FSortOrderRange& Range = OutRanges.AddDefaulted_GetRef();
			Range.SortOrder = SortOrder;
			Range.Offset = Index;
			Range.Count = 1;
		}
	}

	/** The decals of one primitive, gathered on the game thread. */
	struct FDecalGroup
	{
		FSortOrderRange Range;
		FBox WorldBounds = FBox(ForceInit);
		TArray<FDecalInstance> CpuInstances;
		// CPU-built instance transforms are floats, built relative to the first decal and not to the world origin.
		FVector CpuInstanceOrigin = FVector::ZeroVector;
	};

	struct FCpuParticleBuffer;

	/** Particle data of one CPU emitter update, shared by the primitives of the emitter. */
	struct FCpuParticleUpload
	{
		FNiagaraDataBufferRef ParticleData;
		FNiagaraRendererLayout const* Layout = nullptr;
		/** Visible particle indices in draw order. */
		TArray<uint32> SortedParticles;
		TSharedPtr<FCpuParticleBuffer> Buffer;
	};

	/** The CPU particle data of an emitter, one dynamic buffer per stream, holding the last uploaded update. Render thread only. */
	struct FCpuParticleBuffer
	{
		FDynamicReadBuffer FloatData;
		FDynamicReadBuffer HalfData;
		TWeakPtr<FCpuParticleUpload> CurrentUpload;
		uint32 NumParticles = 0;
	};

	template <typename ElementType>
	static void GatherParticleComponent(const uint8* InComponent, TConstArrayView<uint32> InParticles, ElementType* OutValues)
	{
		const ElementType* Component = reinterpret_cast<const ElementType*>(InComponent);
		for (const uint32 ParticleIndex : InParticles)
		{
			*OutValues = Component[ParticleIndex];
			++OutValues;
		}
	}

	/** Allocates InOutStream for at least InNumElements, with slack, when it is smaller. */
	static void ReserveCpuParticleStream(FRHICommandListBase& RHICmdList, const TCHAR* InName, const uint32 InBytesPerElement, const EPixelFormat InFormat, const uint32 InNumComponents, const uint32 InNumParticles, FDynamicReadBuffer& InOutStream)
	{
		if (InOutStream.NumBytes >= InBytesPerElement * InNumComponents * InNumParticles)
		{
			return;
		}

		InOutStream.Release();
		InOutStream.Initialize(RHICmdList, InName, InBytesPerElement, InNumComponents * uint32(AlignCapacity(int32(InNumParticles))), InFormat, BUF_Dynamic);
	}

	/**
	 * Binds the particles of InUpload, so instance I of the range starting at OutParameters.FirstParticle reads particle FirstParticle + I.
	 * The first primitive of the update writes all of them into the emitter buffers in draw order. Each write renames the buffers,
	 * passes recorded before it keep reading the previous update.
	 */
	static void BindCpuParticles(FRHICommandListBase& RHICmdList, TSharedRef<FCpuParticleUpload> const& InUpload, FNiagaraDecalInstancesCS::FParameters& InOutParameters)
	{
		FCpuParticleUpload& Upload = *InUpload;
		FCpuParticleBuffer& Buffer = *Upload.Buffer;
		FNiagaraRendererLayout const& Layout = *Upload.Layout;
		const uint32 NumFloatComponents = Layout.GetTotalFloatComponents_RenderThread();
		const uint32 NumHalfComponents = Layout.GetTotalHalfComponents_RenderThread();

		if (!Buffer.CurrentUpload.HasSameObject(&Upload))
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(NiagaraDecals::UploadCpuParticles);
			FNiagaraDataBuffer const& ParticleData = *Upload.ParticleData;
			const TConstArrayView<uint32> Particles = Upload.SortedParticles;
			const uint32 NumParticles = uint32(Particles.Num());
			check(NumParticles > 0);

			float* FloatData = nullptr;
			if (NumFloatComponents > 0)
			{
				ReserveCpuParticleStream(RHICmdList, TEXT("NiagaraDecalParticleFloatData"), sizeof(float), PF_R32_FLOAT, NumFloatComponents, NumParticles, Buffer.FloatData);
				Buffer.FloatData.Lock(RHICmdList);
				FloatData = reinterpret_cast<float*>(Buffer.FloatData.MappedBuffer);
			}

			FFloat16* HalfData = nullptr;
			if (NumHalfComponents > 0)
			{
				ReserveCpuParticleStream(RHICmdList, TEXT("NiagaraDecalParticleHalfData"), sizeof(FFloat16), PF_R16F, NumHalfComponents, NumParticles, Buffer.HalfData);
				Buffer.HalfData.Lock(RHICmdList);
				HalfData = reinterpret_cast<FFloat16*>(Buffer.HalfData.MappedBuffer);
			}

			for (FNiagaraRendererVariableInfo const& VarInfo : Layout.GetVFVariables_RenderThread())
			{
				const int32 GpuOffset = VarInfo.GetRawGPUOffset();
				if (GpuOffset == INDEX_NONE || !VarInfo.ShouldUpload())
				{
					continue;
				}

				for (int32 ComponentIndex = 0; ComponentIndex < VarInfo.GetNumComponents(); ++ComponentIndex)
				{
					const int32 SourceComponent = VarInfo.GetRawDatasetOffset() + ComponentIndex;
					const uint32 DestinationOffset = uint32(GpuOffset + ComponentIndex) * NumParticles;
					if (VarInfo.IsHalfType())
					{
						check(HalfData);
						GatherParticleComponent(ParticleData.GetComponentPtrHalf(SourceComponent), Particles, HalfData + DestinationOffset);
					}
					else
					{
						check(FloatData);
						GatherParticleComponent(ParticleData.GetComponentPtrFloat(SourceComponent), Particles, FloatData + DestinationOffset);
					}
				}
			}

			if (FloatData)
			{
				Buffer.FloatData.Unlock(RHICmdList);
			}

			if (HalfData)
			{
				Buffer.HalfData.Unlock(RHICmdList);
			}

			Buffer.CurrentUpload = InUpload;
			Buffer.NumParticles = NumParticles;
			Upload.ParticleData.SafeRelease();
			Upload.SortedParticles.Empty();
		}

		check(InOutParameters.FirstParticle + InOutParameters.ParticleCpuCount <= Buffer.NumParticles);

		if (NumFloatComponents > 0)
		{
			InOutParameters.ParticleFloatData = Buffer.FloatData.SRV;
		}

		if (NumHalfComponents > 0)
		{
			InOutParameters.ParticleHalfData = Buffer.HalfData.SRV;
		}

		SetLayoutOffsets(InOutParameters, Layout);
		InOutParameters.ParticleFloatDataStride = Buffer.NumParticles;
	}

#if WITH_NIAGARA_RENDERER_DEBUGDRAW
	void DrawDebugDecals(UWorld* World, TArray<TPair<FTransform, FLinearColor>>&& InDecals)
	{
		if (World == nullptr || InDecals.Num() == 0)
		{
			return;
		}

		// Line Batcher is not thread safe and we could be on any thread, therefore send a task to draw the information safely
		AsyncTask(
			ENamedThreads::GameThread,
			[WeakWorld=MakeWeakObjectPtr(World), Decals_GT=MoveTemp(InDecals)]
			{
				UWorld* World = WeakWorld.Get();
				ULineBatchComponent* LineBatcher = World ? World->GetLineBatcher(UWorld::ELineBatcherType::World) : nullptr;
				if (LineBatcher == nullptr)
				{
					return;
				}

				for (const TPair<FTransform, FLinearColor>& Decal : Decals_GT)
				{
					const FTransform& Transform = Decal.Key;
					const FMatrix DecalMatrix = Transform.ToMatrixWithScale();
					const FBox BoundsBox(-FVector(1), FVector(1));
					LineBatcher->DrawBox(BoundsBox, DecalMatrix, Decal.Value.ToFColor(false), 0, 0.0f);

					const FVector StartLocation = Transform.TransformPosition(FVector(-1.0f, 0.0f, 0.0f));
					const FVector MidLocation = Transform.TransformPosition(FVector(0.0f, 0.0f, 0.0f));
					const float ArrowSize = FMath::Min(Transform.GetScale3D().Y, Transform.GetScale3D().Z) * 0.5f;

					LineBatcher->DrawDirectionalArrow(StartLocation, MidLocation, ArrowSize * ArrowSize, FLinearColor::Red, 0.0f, 0, 1.0f);
				}
			}
		);
	}
#endif
}

FNiagaraRendererDecals::FNiagaraRendererDecals(ERHIFeatureLevel::Type FeatureLevel, const UNiagaraRendererProperties *InProps, const FNiagaraEmitterInstance* Emitter)
	: FNiagaraRenderer(FeatureLevel, InProps, Emitter)
	, CpuParticleBuffer(MakeShared<NiagaraRendererDecalsLocal::FCpuParticleBuffer>())
{
	using namespace NiagaraRendererDecalsLocal;

	const UNiagaraDecalRendererProperties* RendererProperties = CastChecked<const UNiagaraDecalRendererProperties>(InProps);
	RendererLayout = &RendererProperties->RendererLayout;

	FNiagaraDataSet const& DataSet = Emitter->GetParticleData();
	ParticleVisibleOffset = GetParticleIntOffset(DataSet, RendererProperties->DecalVisibleBinding);
	ParticleRendererVisTagOffset = GetParticleIntOffset(DataSet, RendererProperties->RendererVisibilityTagBinding);
}

FNiagaraRendererDecals::~FNiagaraRendererDecals()
{
	// The render state is destroyed before the renderer, releasing here is a safety net (the removal moves to the game thread).
	ensureMsgf(DecalPrimitives.IsEmpty(), TEXT("Niagara decal primitive still in the scene when its renderer is deleted"));
	ReleaseAllDecals();
}

void FNiagaraRendererDecals::ReleaseAllDecals() const
{
	for (TUniquePtr<NiagaraRendererDecalsLocal::FDecalPrimitive>& Primitive : DecalPrimitives)
	{
		NiagaraRendererDecalsLocal::FDecalPrimitive::Release(MoveTemp(Primitive));
	}
	DecalPrimitives.Reset();
}

void FNiagaraRendererDecals::DestroyRenderState_Concurrent()
{
	ReleaseAllDecals();
}

int32 FNiagaraRendererDecals::GetNumDecalPrimitives() const
{
	return DecalPrimitives.Num();
}

int32 FNiagaraRendererDecals::GetDecalPrimitiveCapacity() const
{
	int32 Capacity = 0;
	for (TUniquePtr<NiagaraRendererDecalsLocal::FDecalPrimitive> const& Primitive : DecalPrimitives)
	{
		Capacity += Primitive->GetCapacity();
	}
	return Capacity;
}

FPrimitiveViewRelevance FNiagaraRendererDecals::GetViewRelevance(const FSceneView* View, const FNiagaraSceneProxy *SceneProxy)const
{
	FPrimitiveViewRelevance Result;
	Result.bDrawRelevance = false;
	Result.bShadowRelevance = false;
	Result.bDynamicRelevance = false;
	Result.bOpaque = false;
	Result.bHasSimpleLights = false;

	return Result;
}

FNiagaraDynamicDataBase* FNiagaraRendererDecals::GenerateDynamicData(const FNiagaraSceneProxy* Proxy, const UNiagaraRendererProperties* InProperties, const FNiagaraEmitterInstance* Emitter) const
{
	using namespace NiagaraRendererDecalsLocal;
	TRACE_CPUPROFILER_EVENT_SCOPE(FNiagaraRendererDecals::GenerateDynamicData);

	// Get DataToRender
	const FNiagaraDataSet& DataSet = Emitter->GetParticleData();
	const FNiagaraDataBuffer* DataToRender = DataSet.GetCurrentData();
	FNiagaraSystemInstance* SystemInstance = Emitter->GetParentSystemInstance();
	const bool bGPUSimulation = Emitter->GetSimTarget() == ENiagaraSimTarget::GPUComputeSim;
	if ((DataToRender == nullptr && !bGPUSimulation) || SystemInstance == nullptr || !IsRendererEnabled(InProperties, Emitter) || !GRendererEnabled)
	{
		ReleaseAllDecals();
		return nullptr;
	}

	// The writer comes from the global shader map of GMaxRHIShaderPlatform. Without it (mobile by default) GPU emitters
	// draw no decals.
	const bool bWriterSupported = FNiagaraDecalInstancesCS::IsSupported(GMaxRHIShaderPlatform);
	if (bGPUSimulation && !bWriterSupported)
	{
		ReleaseAllDecals();
		return nullptr;
	}

	UWorld* World = SystemInstance->GetWorld();
	check(World && World->Scene);
	FSceneInterface& Scene = *World->Scene;

	if (WeakWorld.Get() != World)
	{
		ReleaseAllDecals();
		WeakWorld = World;
	}

	// Decals follow the visibility of a UNiagaraComponent host. Any other host draws through its own proxy.
	USceneComponent* OwnerComponent = SystemInstance->IsHostedByNiagaraComponent() ? SystemInstance->GetAttachComponent() : nullptr;
	const UNiagaraDecalRendererProperties* RendererProperties = CastChecked<const UNiagaraDecalRendererProperties>(InProperties);

	// Note: We use the owner transform for local space simulations as disabling requires current frame data means the one inside the simulation is old and causes a mismatch with sprite / mesh renderers
	const bool bUseLocalSpace = UseLocalSpace(Proxy);
	const FTransform InstanceSimToWorld = SystemInstance->GetLWCSimToWorld(bUseLocalSpace);
	const FTransform SimToWorld = bUseLocalSpace ? SystemInstance->GetOwnerWorldTransform().Get(InstanceSimToWorld) : InstanceSimToWorld;
	const FNiagaraPosition DefaultPos = FVector3f::ZeroVector;
	const FQuat4f DefaultRot = UNiagaraDecalRendererProperties::GetDefaultOrientation();
	const FVector3f DefaultSize = UNiagaraDecalRendererProperties::GetDefaultDecalSize();
	const FNiagaraBool DefaultVisible = UNiagaraDecalRendererProperties::GetDefaultDecalVisible();
	const float DefaultFade = UNiagaraDecalRendererProperties::GetDefaultDecalFade();
	const int32 DefaultSortOrder = UNiagaraDecalRendererProperties::GetDefaultDecalSortOrder();

	if (RendererProperties->MaterialParameters.HasAnyBindings())
	{
		ProcessMaterialParameterBindings(RendererProperties->MaterialParameters, Emitter, MakeArrayView(BaseMaterials_GT));
	}

	// Get default values which might be none particle parameters
	const FNiagaraParameterStore& ParameterStore = Emitter->GetRendererBoundVariables();
	const bool LocalDefaultVisible = ParameterStore.GetParameterValueOrDefault(RendererProperties->DecalVisibleBinding.GetParamMapBindableVariable(), DefaultVisible).GetValue();
	const int32 LocalDefaultVisTag = ParameterStore.GetParameterValueOrDefault(RendererProperties->RendererVisibilityTagBinding.GetParamMapBindableVariable(), RendererProperties->RendererVisibility);
	const FVector3f LocalDefaultSimPos = ParameterStore.GetParameterValueOrDefault(RendererProperties->PositionBinding.GetParamMapBindableVariable(), DefaultPos);
	const FQuat4f LocalDefaultSimRot = ParameterStore.GetParameterValueOrDefault(RendererProperties->DecalOrientationBinding.GetParamMapBindableVariable(), DefaultRot).GetNormalized();
	const FVector3f LocalDefaultSize = ParameterStore.GetParameterValueOrDefault(RendererProperties->DecalSizeBinding.GetParamMapBindableVariable(), DefaultSize);
	const FLinearColor LocalDefaultDecalColor = ParameterStore.GetParameterValueOrDefault(RendererProperties->DecalColorBinding.GetParamMapBindableVariable(), FLinearColor::White);
	const float LocalDefaultFade = ParameterStore.GetParameterValueOrDefault(RendererProperties->DecalFadeBinding.GetParamMapBindableVariable(), DefaultFade);
	// Sort order against other decals unless it is authored per particle: the value of an emitter, system or user parameter binding.

	const int32 LocalDefaultSortOrder = ParameterStore.GetParameterValueOrDefault(RendererProperties->DecalSortOrderBinding.GetParamMapBindableVariable(), DefaultSortOrder);

	// Settings of the primitives, the sort order is set per primitive.
	FDecalPrimitiveSettings Settings;
	Settings.Material = FDecalSceneProxy::GetEffectiveDecalMaterial(BaseMaterials_GT.Num() ? BaseMaterials_GT[0] : nullptr);
	if (OwnerComponent)
	{
		const AActor* OwnerActor = OwnerComponent->GetOwner();
		Settings.bDrawInGame = OwnerComponent->GetVisibleFlag() && !OwnerComponent->bHiddenInGame && !(OwnerActor && OwnerActor->IsHidden());
		Settings.bDrawInEditor = OwnerComponent->GetVisibleFlag();
#if WITH_EDITOR
		Settings.bDrawInEditor &= !(OwnerActor && OwnerActor->IsHiddenEd());
#endif
	}
	else
	{
		Settings.bDrawInGame = Proxy->IsDrawnInGame();
		Settings.bDrawInEditor = Proxy->IsDrawnInEditor();
	}

	// CPU simulations build CPU instances on mobile scenes unless the platform opts in to the compute writer
	// (fx.Niagara.DecalRenderer.MobileGPUInstances). GPU simulations always write from compute.
	const bool bComputeWriter = bWriterSupported && FNiagaraDecalInstancesCS::IsSupported(Scene.GetShaderPlatform());
	Settings.bCPUBuiltInstances = !bGPUSimulation && !bComputeWriter;

	const bool bParticleSource = RendererProperties->SourceMode == ENiagaraRendererSourceDataMode::Particles;
	const bool bReadGPUParticles = bGPUSimulation && bParticleSource;
	const float FadeTimeSeconds = float(World->TimeSeconds);
	const FVector3f LWCTile = SystemInstance->GetLWCTile();
	const FVector TileOffset = FVector(LWCTile) * FLargeWorldRenderScalar::GetTileSize();

	// Writer constants. Simulation to world relative to the LWC tile, the writer adds the tile.
	FNiagaraDecalInstancesCS::FParameters WriterConstants;
	FMemory::Memzero(WriterConstants);
	WriterConstants.ParticleGpuCountOffset = uint32(INDEX_NONE);
	WriterConstants.PositionComponentOffset = INDEX_NONE;
	WriterConstants.OrientationComponentOffset = INDEX_NONE;
	WriterConstants.SizeComponentOffset = INDEX_NONE;
	WriterConstants.ColorComponentOffset = INDEX_NONE;
	WriterConstants.FadeComponentOffset = INDEX_NONE;
	WriterConstants.VisibleComponentOffset = INDEX_NONE;
	WriterConstants.VisibilityTagComponentOffset = INDEX_NONE;
	WriterConstants.DefaultPosition = LocalDefaultSimPos;
	WriterConstants.DefaultOrientation = FVector4f(LocalDefaultSimRot.X, LocalDefaultSimRot.Y, LocalDefaultSimRot.Z, LocalDefaultSimRot.W);
	WriterConstants.DefaultSize = LocalDefaultSize;
	WriterConstants.DefaultColor = FVector4f(LocalDefaultDecalColor);
	WriterConstants.DefaultFade = LocalDefaultFade;
	WriterConstants.DefaultVisible = LocalDefaultVisible ? 1 : 0;
	WriterConstants.DefaultVisibilityTag = LocalDefaultVisTag;
	WriterConstants.RendererVisibility = RendererProperties->RendererVisibility;
	WriterConstants.SimToWorldTranslation = FVector3f(SimToWorld.GetTranslation() - TileOffset);
	const FQuat4f SimToWorldRotation = FQuat4f(SimToWorld.GetRotation());
	WriterConstants.SimToWorldRotation = FVector4f(SimToWorldRotation.X, SimToWorldRotation.Y, SimToWorldRotation.Z, SimToWorldRotation.W);
	WriterConstants.SimToWorldScale = FVector3f(SimToWorld.GetScale3D());
	WriterConstants.SimulationLWCTile = LWCTile;
	WriterConstants.FadeTimeSeconds = FadeTimeSeconds;
	WriterConstants.FadeScreenSize = RendererProperties->DecalScreenSizeFade;

	// Gather the decals of each primitive: the count, bounds, and on mobile the CPU-built instances.
	TArray<FDecalGroup, TInlineAllocator<1>> Groups;
	TSharedPtr<FCpuParticleUpload> CpuUpload;
	bool bSplitBySortOrder = false;
#if WITH_NIAGARA_RENDERER_DEBUGDRAW
	const bool bDebugDraw = RendererProperties->IsDebugDrawEnabled();
#else
	const bool bDebugDraw = false;
#endif
	TArray<TPair<FTransform, FLinearColor>> DebugDecals;

	// One decal at world InPosition, InRotation, of half size InHalfSize, for CPU-built instances, bounds and debug draw.
	const float FadeScreenSize = RendererProperties->DecalScreenSizeFade;
	const bool bCPUBuiltInstances = Settings.bCPUBuiltInstances;
	const auto AddCpuDecal = [&DebugDecals, bDebugDraw, bCPUBuiltInstances, FadeTimeSeconds, FadeScreenSize](FDecalGroup& InOutGroup, FVector const& InPosition, FQuat const& InRotation, FVector const& InHalfSize, FLinearColor const& InColor, const float InFade)
	{
		InOutGroup.WorldBounds += FBox::BuildAABB(InPosition, FVector(InHalfSize.Size()));
		if (bCPUBuiltInstances)
		{
			if (InOutGroup.CpuInstances.IsEmpty())
			{
				InOutGroup.CpuInstanceOrigin = InPosition;
			}
			FDecalInstance& Instance = InOutGroup.CpuInstances.AddDefaulted_GetRef();
			// Unsigned size: a negative size would mirror the instance, the cull mode of the draw is per primitive.
			Instance.LocalToPrimitive = FDecalInstance::MakeLocalToPrimitive(FTransform(InRotation, InPosition - InOutGroup.CpuInstanceOrigin), InHalfSize.GetAbs());
			Instance.Color = InColor;
			Instance.LifetimeFade = FDecalLifetimeFade::Make(FadeTimeSeconds - (1.0f - FMath::Clamp(InFade, 0.0f, 1.0f)), 1.0f, 0.0f, 0.0f, 0.0f);
			Instance.FadeScreenSize = FadeScreenSize;
		}
		if (bDebugDraw)
		{
			DebugDecals.Emplace(FTransform(InRotation, InPosition, InHalfSize), InColor);
		}
	};

	if (bReadGPUParticles)
	{
		// GPU simulations: the count is the game thread estimate (the GPU count can lag a frame or two), the writer reads the
		// real count. Bounds from the owner (GPU emitters use fixed bounds).
		FDecalGroup& Group = Groups.AddDefaulted_GetRef();
		Group.Range.SortOrder = LocalDefaultSortOrder;
		Group.Range.Count = Emitter->GetNumParticles();
		if (DataSet.RequiresPersistentIDs())
		{
			// Slots are persistent ID indices (stable instance order), the capacity covers the allocated IDs.
			Group.Range.Count = FMath::Max(Group.Range.Count, int32(DataSet.GetGPUNumAllocatedIDs()));
		}
		if (OwnerComponent)
		{
			Group.WorldBounds = OwnerComponent->Bounds.GetBox();
		}
		else if (SystemInstance->GetLocalBounds().IsValid)
		{
			Group.WorldBounds = SystemInstance->GetLocalBounds().TransformBy(SystemInstance->GetWorldSpaceTransform());
		}
		else
		{
			Group.WorldBounds = FBox::BuildAABB(SystemInstance->GetWorldSpaceLocation(), FVector(1.0e6));
		}

		WriterConstants.VisibleComponentOffset = ParticleVisibleOffset;
		WriterConstants.VisibilityTagComponentOffset = ParticleRendererVisTagOffset;
	}
	else if (bParticleSource)
	{
		// CPU simulations: the visible particles, in particle order.
		const auto PositionReader = RendererProperties->PositionDataSetAccessor.GetReader(DataSet);
		const auto RotationReader = RendererProperties->DecalOrientationDataSetAccessor.GetReader(DataSet);
		const auto SizeReader = RendererProperties->DecalSizeDataSetAccessor.GetReader(DataSet);
		const auto ColorReader = RendererProperties->DecalColorDataSetAccessor.GetReader(DataSet);
		const auto FadeReader = RendererProperties->DecalFadeDataSetAccessor.GetReader(DataSet);
		const auto VisibleReader = RendererProperties->DecalVisibleAccessor.GetReader(DataSet);
		const auto VisTagReader = RendererProperties->RendererVisibilityTagAccessor.GetReader(DataSet);

		const uint32 NumParticles = DataToRender->GetNumInstances();
		TArray<uint32> VisibleParticles;
		VisibleParticles.Reserve(NumParticles);
		for (uint32 ParticleIndex = 0; ParticleIndex < NumParticles; ++ParticleIndex)
		{
			const bool bVisible = VisibleReader.GetSafe(ParticleIndex, LocalDefaultVisible).GetValue();
			const int32 VisTag = VisTagReader.GetSafe(ParticleIndex, LocalDefaultVisTag);
			if (bVisible && VisTag == RendererProperties->RendererVisibility)
			{
				VisibleParticles.Add(ParticleIndex);
			}
		}

		// Instance order is draw order. CPU simulations keep survivors in order and append spawns, so the particle order
		// is already the unique ID order. Only an authored per-particle sort order needs a sort, it is also the order
		// against other decals, one primitive per value.
		const auto SortOrderReader = RendererProperties->DecalSortOrderDataSetAccessor.GetReader(DataSet);
		TArray<FSortOrderRange> Ranges;
		bSplitBySortOrder = SortOrderReader.IsValid() && RendererProperties->bSortOrderPerParticle;
		if (bSplitBySortOrder)
		{
			VisibleParticles.StableSort([&SortOrderReader, LocalDefaultSortOrder](const uint32 A, const uint32 B)
			{
				return SortOrderReader.GetSafe(A, LocalDefaultSortOrder) < SortOrderReader.GetSafe(B, LocalDefaultSortOrder);
			});

			TArray<int32> SortOrders;
			SortOrders.Reserve(VisibleParticles.Num());
			for (const uint32 ParticleIndex : VisibleParticles)
			{
				SortOrders.Add(SortOrderReader.GetSafe(ParticleIndex, LocalDefaultSortOrder));
			}
			BuildSortOrderRanges(SortOrders, GMaxSortOrderPrimitives, Ranges);
		}
		else
		{
			FSortOrderRange& Range = Ranges.AddDefaulted_GetRef();
			Range.SortOrder = LocalDefaultSortOrder;
			Range.Count = VisibleParticles.Num();
		}

		Groups.Reserve(Ranges.Num());
		for (FSortOrderRange const& Range : Ranges)
		{
			FDecalGroup& Group = Groups.AddDefaulted_GetRef();
			Group.Range = Range;
			if (bCPUBuiltInstances)
			{
				Group.CpuInstances.Reserve(Range.Count);
			}

			for (int32 DecalIndex = Range.Offset; DecalIndex < Range.Offset + Range.Count; ++DecalIndex)
			{
				const uint32 ParticleIndex = VisibleParticles[DecalIndex];
				const FVector3f SimPos = PositionReader.GetSafe(ParticleIndex, LocalDefaultSimPos);
				const FQuat4f SimRot = RotationReader.GetSafe(ParticleIndex, LocalDefaultSimRot).GetNormalized();
				const FVector3f Size = SizeReader.GetSafe(ParticleIndex, LocalDefaultSize);
				const FLinearColor DecalColor = ColorReader.GetSafe(ParticleIndex, LocalDefaultDecalColor);
				const float Fade = FadeReader.GetSafe(ParticleIndex, LocalDefaultFade);

				const FVector Position = SimToWorld.TransformPosition(FVector(SimPos));
				const FQuat Rotation = SimToWorld.TransformRotation(FQuat(SimRot));
				AddCpuDecal(Group, Position, Rotation, FVector(Size * 0.5f), DecalColor, Fade);
			}
		}

		if (!bCPUBuiltInstances && VisibleParticles.Num() > 0)
		{
			CpuUpload = MakeShared<FCpuParticleUpload>();
			CpuUpload->ParticleData = DataSet.GetCurrentData();
			CpuUpload->Layout = RendererLayout;
			CpuUpload->SortedParticles = MoveTemp(VisibleParticles);
			CpuUpload->Buffer = CpuParticleBuffer;
		}

		// Visibility already applied.
		WriterConstants.DefaultVisible = 1;
		WriterConstants.DefaultVisibilityTag = RendererProperties->RendererVisibility;
	}
	else
	{
		// Emitter source mode: one decal from the bound parameters, the writer uses its defaults (no particle data).
		//-OPT: Emitter mode we should be able to cache the parameter offset rather than search each frame
		FDecalGroup& Group = Groups.AddDefaulted_GetRef();
		Group.Range.SortOrder = LocalDefaultSortOrder;
		if (LocalDefaultVisible && LocalDefaultVisTag == RendererProperties->RendererVisibility)
		{
			Group.Range.Count = 1;
			const FVector Position = SimToWorld.TransformPosition(FVector(LocalDefaultSimPos));
			const FQuat Rotation = SimToWorld.TransformRotation(FQuat(LocalDefaultSimRot));
			AddCpuDecal(Group, Position, Rotation, FVector(LocalDefaultSize * 0.5f), LocalDefaultDecalColor, LocalDefaultFade);
		}
	}

#if WITH_NIAGARA_RENDERER_DEBUGDRAW
	if (bDebugDraw)
	{
		DrawDebugDecals(World, MoveTemp(DebugDecals));
	}
#endif

	// Writes InNumDecals decals from the CPU particles of InUpload, or from the writer defaults without an upload.
	const auto WriteCpuDecals = [](FDecalPrimitive& InOutPrimitive, FNiagaraDecalInstancesCS::FParameters const& InConstants, TSharedPtr<FCpuParticleUpload> const& InUpload, FSortOrderRange const& InRange)
	{
		FNiagaraDecalInstancesCS::FParameters Constants = InConstants;
		Constants.NumInstances = uint32(InOutPrimitive.GetCapacity());
		Constants.ParticleCpuCount = uint32(InRange.Count);
		Constants.FirstParticle = uint32(InRange.Offset);
		InOutPrimitive.WriteGPUInstances(FGPUSceneWriteDelegate::CreateLambda(
			[Constants, InUpload](FRDGBuilder& GraphBuilder, const FGPUSceneWriteDelegateParams& Params)
			{
				FNiagaraDecalInstancesCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FNiagaraDecalInstancesCS::FParameters>();
				*PassParameters = Constants;

				if (InUpload.IsValid() && PassParameters->ParticleCpuCount > 0)
				{
					BindCpuParticles(GraphBuilder.RHICmdList, InUpload.ToSharedRef(), *PassParameters);
				}
				NiagaraRendererDecalsLocal::AddWriteDecalInstancesPass(GraphBuilder, Params, PassParameters);
			}));
	};

	TArray<TUniquePtr<FDecalPrimitive>> PreviousPrimitives = MoveTemp(DecalPrimitives);
	DecalPrimitives.Reset();

	for (FDecalGroup& Group : Groups)
	{
		const int32 NumDecals = Group.Range.Count;
		Settings.SortOrder = Group.Range.SortOrder;

		TUniquePtr<FDecalPrimitive> Primitive;
		const int32 PreviousIndex = PreviousPrimitives.IndexOfByPredicate([&Settings](TUniquePtr<FDecalPrimitive> const& InPrimitive)
		{
			return InPrimitive->GetSettings().SortOrder == Settings.SortOrder;
		});
		if (PreviousIndex != INDEX_NONE)
		{
			Primitive = MoveTemp(PreviousPrimitives[PreviousIndex]);
			PreviousPrimitives.RemoveAtSwap(PreviousIndex);
		}

		// Growing re-adds the primitive with slack, shrinking waits until the count stayed low for a while. CPU-built
		// instances cannot be hidden, so their primitive has exactly the decal count.
		bool bReAdd = !Primitive.IsValid() || !(Primitive->GetSettings() == Settings);
		int32 Capacity = Primitive.IsValid() ? Primitive->GetCapacity() : 0;
		if (bCPUBuiltInstances)
		{
			bReAdd |= Capacity != NumDecals;
			Capacity = NumDecals;
		}
		else if (!bReAdd)
		{
			if (NumDecals > Capacity)
			{
				bReAdd = true;
			}
			else if (Capacity > 4 * CapacityAlignment && NumDecals * 4 < Capacity)
			{
				bReAdd = ++Primitive->NumUpdatesBelowCapacity > GShrinkDelayUpdates;
			}
			else
			{
				Primitive->NumUpdatesBelowCapacity = 0;
			}
		}
		if (bReAdd && !bCPUBuiltInstances)
		{
			Capacity = AlignCapacity(NumDecals);
		}

		if (NumDecals == 0 && (bReAdd || bCPUBuiltInstances))
		{
			// Nothing to draw and no primitive worth keeping.
			FDecalPrimitive::Release(MoveTemp(Primitive));
			continue;
		}

		if (!Group.WorldBounds.IsValid)
		{
			Group.WorldBounds = FBox::BuildAABB(SimToWorld.GetLocation(), FVector(1.0));
		}

		if (bReAdd)
		{
			FDecalPrimitive::Release(MoveTemp(Primitive));
			Primitive = MakeUnique<FDecalPrimitive>(Scene, OwnerComponent, Settings, Capacity, Group.WorldBounds, MoveTemp(Group.CpuInstances), Group.CpuInstanceOrigin);
			++NumPrimitiveAdds;
		}
		else
		{
			Primitive->UpdateBounds(Group.WorldBounds);
			if (bCPUBuiltInstances)
			{
				// CPU-built instance transforms are relative to the (fixed) primitive transform.
				RebaseCpuInstances(Group.CpuInstances, Group.CpuInstanceOrigin, Primitive->GetPrimitiveToWorld().GetLocation());
				Primitive->UpdateCPUBuiltInstances(MoveTemp(Group.CpuInstances));
			}
		}
		Primitive->NumEmptyUpdates = 0;

		// Write the GPU-only instances in place, every update.
		if (bReadGPUParticles)
		{
			WriterConstants.NumInstances = uint32(Primitive->GetCapacity());
			INiagaraComputeDataBufferInterface* ComputeDataBufferInterface = Emitter->GetComputeDataBufferInterface();
			FNiagaraGpuComputeDispatchInterface* ComputeDispatchInterface = FNiagaraGpuComputeDispatchInterface::Get(World);
			Primitive->WriteGPUInstances(FGPUSceneWriteDelegate::CreateLambda(
				[WriterConstants, ComputeDataBufferInterface, ComputeDispatchInterface, Layout = RendererLayout](FRDGBuilder& GraphBuilder, const FGPUSceneWriteDelegateParams& Params)
				{
					FNiagaraDecalInstancesCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FNiagaraDecalInstancesCS::FParameters>();
					*PassParameters = WriterConstants;

					// The last simulated particle data, as the other renderers draw it.
					FNiagaraDataBuffer* ParticleData = ComputeDataBufferInterface ? ComputeDataBufferInterface->GetDataToRender(GraphBuilder.RHICmdList, false) : nullptr;
					if (ParticleData && ComputeDispatchInterface)
					{
						SetLayoutOffsets(*PassParameters, *Layout);
						PassParameters->ParticleCpuCount = ParticleData->GetNumInstances();
						PassParameters->ParticleGpuCountOffset = ParticleData->GetGPUInstanceCountBufferOffset();
						PassParameters->ParticleCountBuffer = FNiagaraRenderer::GetSrvOrDefaultUInt(ComputeDispatchInterface->GetGPUInstanceCounterManager().GetInstanceCountBuffer());
						PassParameters->ParticleFloatDataStride = uint32(FMath::Max(ParticleData->GetFloatStride() / sizeof(float), ParticleData->GetHalfStride() / sizeof(FFloat16)));
						PassParameters->ParticleIntDataStride = uint32(ParticleData->GetInt32Stride() / sizeof(int32));
						PassParameters->ParticleFloatData = FNiagaraRenderer::GetSrvOrDefaultFloat(ParticleData->GetGPUBufferFloat());
						PassParameters->ParticleHalfData = FNiagaraRenderer::GetSrvOrDefaultHalf(ParticleData->GetGPUBufferHalf());
						PassParameters->ParticleIntData = FNiagaraRenderer::GetSrvOrDefaultInt(ParticleData->GetGPUBufferInt());
						const FNiagaraDataSet* ParticleDataSet = ParticleData->GetOwner();
						if (ParticleDataSet && ParticleDataSet->RequiresPersistentIDs() && ParticleData->GetGPUIDToIndexTable().SRV.IsValid())
						{
							PassParameters->UseIDToIndexTable = 1;
							PassParameters->NumParticleIDs = ParticleDataSet->GetGPUNumAllocatedIDs();
							PassParameters->ParticleIDToIndexTable = ParticleData->GetGPUIDToIndexTable().SRV;
						}
					}
					else
					{
						// No simulated data yet, hide every slot.
						PassParameters->ParticleCpuCount = 0;
						PassParameters->ParticleGpuCountOffset = uint32(INDEX_NONE);
					}
					NiagaraRendererDecalsLocal::AddWriteDecalInstancesPass(GraphBuilder, Params, PassParameters);
				}));
		}
		else if (!bCPUBuiltInstances)
		{
			WriteCpuDecals(*Primitive, WriterConstants, CpuUpload, Group.Range);
		}

		DecalPrimitives.Add(MoveTemp(Primitive));
	}

	// Primitives without a decal this update. Per-particle sort orders come and go, so theirs wait hidden for a while.
	for (TUniquePtr<FDecalPrimitive>& Primitive : PreviousPrimitives)
	{
		Settings.SortOrder = Primitive->GetSettings().SortOrder;
		const bool bKeep = bSplitBySortOrder && !bCPUBuiltInstances && Primitive->GetSettings() == Settings;
		if (!bKeep || ++Primitive->NumEmptyUpdates > GShrinkDelayUpdates)
		{
			FDecalPrimitive::Release(MoveTemp(Primitive));
			continue;
		}

		WriteCpuDecals(*Primitive, WriterConstants, nullptr, FSortOrderRange());
		DecalPrimitives.Add(MoveTemp(Primitive));
	}

	return nullptr;
}

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraDecalSortOrderRangesTest, "System.Plugins.Niagara.DecalRenderer.SortOrderRanges", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FNiagaraDecalSortOrderRangesTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraRendererDecalsLocal;

	const auto TestRanges = [this](const TCHAR* InWhat, TConstArrayView<int32> InSortedValues, const int32 InMaxRanges, TConstArrayView<FSortOrderRange> InExpected)
	{
		TArray<FSortOrderRange> Ranges;
		BuildSortOrderRanges(InSortedValues, InMaxRanges, Ranges);
		if (!TestEqual(FString::Printf(TEXT("%s: number of ranges"), InWhat), Ranges.Num(), InExpected.Num()))
		{
			return;
		}
		for (int32 Index = 0; Index < Ranges.Num(); ++Index)
		{
			TestEqual(FString::Printf(TEXT("%s: sort order of range %d"), InWhat, Index), Ranges[Index].SortOrder, InExpected[Index].SortOrder);
			TestEqual(FString::Printf(TEXT("%s: offset of range %d"), InWhat, Index), Ranges[Index].Offset, InExpected[Index].Offset);
			TestEqual(FString::Printf(TEXT("%s: count of range %d"), InWhat, Index), Ranges[Index].Count, InExpected[Index].Count);
		}
	};

	const int32 Values[] = { -2, -2, 0, 3, 3, 3, 7, 9 };
	const FSortOrderRange AllValues[] = { { -2, 0, 2 }, { 0, 2, 1 }, { 3, 3, 3 }, { 7, 6, 1 }, { 9, 7, 1 } };
	const FSortOrderRange CappedAtThree[] = { { -2, 0, 2 }, { 0, 2, 1 }, { 3, 3, 5 } };
	const FSortOrderRange OneRange[] = { { -2, 0, 8 } };

	TestRanges(TEXT("No decals"), TConstArrayView<int32>(), 16, TConstArrayView<FSortOrderRange>());
	TestRanges(TEXT("Below the cap"), Values, 16, AllValues);
	TestRanges(TEXT("At the cap"), Values, 5, AllValues);
	TestRanges(TEXT("Above the cap"), Values, 3, CappedAtThree);
	TestRanges(TEXT("Cap of one"), Values, 1, OneRange);
	TestRanges(TEXT("Cap of zero"), Values, 0, OneRange);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
