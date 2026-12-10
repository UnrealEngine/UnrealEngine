// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DistanceField/DistanceFieldSceneExtension.h"
#include "ScenePrivate.h"
#include "DistanceFieldLightingShared.h"
#include "DistanceFieldAmbientOcclusion.h"
#include "PrimitiveSceneExtension.h"
#include "ScenePrimitiveUpdates.h"
#include "StateStream/StateStreamRenderInterface.h"
#include "RHI.h"
#include "DistanceFieldAtlas.h"
#include "GameFramework/WorldSettings.h"

IMPLEMENT_SCENE_EXTENSION(FDistanceFieldSceneExtension);

FPrimitiveRemoveInfo::FPrimitiveRemoveInfo(const FPrimitiveSceneInfo* InPrimitive, const FDistanceFieldRegistration& InRegistration)
	: DistanceFieldInstanceIndices(InRegistration.InstanceIndices)
	, DistanceFieldDataId(InRegistration.DataId)
	, bOftenMoving(InPrimitive->Proxy->IsOftenMoving())
{
}

FHeightFieldPrimitiveRemoveInfo::FHeightFieldPrimitiveRemoveInfo(const FPrimitiveSceneInfo* InPrimitive, const FDistanceFieldRegistration& InRegistration)
	: FPrimitiveRemoveInfo(InPrimitive, InRegistration)
{
	const FBoxSphereBounds Bounds = InPrimitive->Proxy->GetBounds();
	WorldBounds = Bounds.GetBox();
}

bool FDistanceFieldSceneExtension::IncludePrimitiveInSceneData(bool bTrackAllPrimitives, const FPrimitiveSceneProxy* Proxy)
{
	return PrimitiveNeedsDistanceFieldSceneData(
		bTrackAllPrimitives,
		Proxy->CastsDynamicIndirectShadow(),
		Proxy->AffectsDistanceFieldLighting(),
		Proxy->IsDrawnInGame(),
		Proxy->CastsHiddenShadow(),
		Proxy->CastsDynamicShadow(),
		Proxy->AffectsDynamicIndirectLighting(),
		Proxy->AffectsIndirectLightingWhileHidden());
}


FDistanceFieldSceneExtension::FDistanceFieldSceneExtension(FScene& InScene)
	: ISceneExtension(InScene)
	, IndirectionAtlasLayout(8, 8, 8, 512, 512, 512, false, true, false)
	, PendingUpdatePrimitives(InScene.PrimitiveData)
	, PendingRemovePrimitives(InScene.PrimitiveData)
	, Registrations(InScene.PrimitiveData)
	, HeightFieldAtlasGeneration(0)
	, HFVisibilityAtlasGenerattion(0)
{
	ObjectBuffers = nullptr;
	HeightFieldObjectBuffers = nullptr;

	const EShaderPlatform ShaderPlatform = InScene.GetShaderPlatform();
	bTrackAllPrimitives = ShouldAllPrimitivesHaveDistanceField(ShaderPlatform);
	bCanUse16BitObjectIndices = RHISupportsBufferLoadTypeConversion(ShaderPlatform);

	StreamingRequestReadbackBuffers.AddZeroed(MaxStreamingReadbackBuffers);
}

FDistanceFieldSceneExtension::~FDistanceFieldSceneExtension()
{
	delete ObjectBuffers;
	delete HeightFieldObjectBuffers;

	for (FRHIGPUBufferReadback* ReadbackBuffer : StreamingRequestReadbackBuffers)
	{
		delete ReadbackBuffer;
	}
}

bool FDistanceFieldSceneExtension::ShouldCreateExtension(FScene& InScene)
{
	// Preserve the legacy always-allocated semantics.
	return true;
}

ISceneExtensionUpdater* FDistanceFieldSceneExtension::CreateUpdater()
{
	return new FDistanceFieldSceneExtensionUpdater(*this);
}

ISceneExtensionRenderer* FDistanceFieldSceneExtension::CreateRenderer(FSceneRendererBase& InSceneRenderer, const FEngineShowFlags& EngineShowFlags)
{
	// Deferred and mobile scene renderers render distance field AO; the bare base renderer has no views.
	if (!InSceneRenderer.AsSceneRenderer())
	{
		return nullptr;
	}
	return new FDistanceFieldSceneRenderer(InSceneRenderer);
}

FDistanceFieldSceneRenderer::FDistanceFieldSceneRenderer(FSceneRendererBase& InSceneRenderer)
	: ISceneExtensionRenderer(InSceneRenderer)
{
	AOEndpointOffered.Init(false, Views.Num());
}

void FDistanceFieldSceneExtension::InitExtension(FScene& InScene)
{
	// The realloc pass in PostSceneUpdate compares against previous allocation values to skip payload-only changes.
	Scene.PrimitiveData.InstanceDataAllocations.EnableCopyOnWrite();
}

void FDistanceFieldSceneExtension::UpdateSceneSettings(const AWorldSettings& WorldSettings)
{
	const float InDefaultMaxDistanceFieldOcclusionDistance = WorldSettings.DefaultMaxDistanceFieldOcclusionDistance;
	const float InGlobalDistanceFieldViewDistance = WorldSettings.GlobalDistanceFieldViewDistance;
	ENQUEUE_RENDER_COMMAND(UpdateDistanceFieldSceneSettings)(
		[this, InDefaultMaxDistanceFieldOcclusionDistance, InGlobalDistanceFieldViewDistance](FRHICommandListBase&)
		{
			DefaultMaxDistanceFieldOcclusionDistance = InDefaultMaxDistanceFieldOcclusionDistance;
			GlobalDistanceFieldViewDistance = InGlobalDistanceFieldViewDistance;
		});
}

void FDistanceFieldSceneExtensionUpdater::PreSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePreUpdateChangeSet& ChangeSet)
{
	FScene& Scene = Extension->Scene;

	const auto SceneInfos = Scene.PrimitiveData.SceneInfos.GetReadView();
	const auto Registrations = Extension->Registrations.GetReadView();

	// Snapshot deleted primitives' registrations while they are still alive; consumed in PostSceneUpdate.
	for (SceneData::FPrimitiveId ScenePrimitiveId : Scene.PrimitiveData.GetIdView(Scene.PrimitiveData.MakeFilter().OnlyDeleted()))
	{
		if (Registrations.Contains(ScenePrimitiveId) && !Registrations[ScenePrimitiveId].InstanceIndices.IsEmpty())
		{
			FPrimitiveSceneInfo* PrimitiveSceneInfo = SceneInfos[ScenePrimitiveId];

			checkf(PrimitiveSceneInfo->Proxy->SupportsDistanceFieldRepresentation() || PrimitiveSceneInfo->Proxy->SupportsHeightfieldRepresentation(),
				TEXT("Primitive is registered in the Distance Field Scene but its proxy no longer supports a distance field or heightfield representation. This can happen if the proxy's properties have changed without recreating its render state."));

			const FDistanceFieldRegistration& Registration = Registrations[ScenePrimitiveId];

			if (Registration.bSupportsDistanceFieldRepresentation)
			{
				PrimitiveRemoves.Add(FPrimitiveRemoveInfo(PrimitiveSceneInfo, Registration));
			}

			if (Registration.bSupportsHeightfieldRepresentation)
			{
				// Balances the allocation made when the registration was created.
				Extension->RemoveHeightFieldAtlasAllocations(PrimitiveSceneInfo);
				HeightFieldRemoves.Add(FHeightFieldPrimitiveRemoveInfo(PrimitiveSceneInfo, Registration));
			}
		}
	}
}

void FDistanceFieldSceneExtensionUpdater::PostSceneUpdate(FRDGBuilder& GraphBuilder, const FScenePostUpdateChangeSet& ChangeSet)
{
	FScene& Scene = Extension->Scene;

	// Primitives added this update are picked up by ProcessPendingOperations via the added-ids filter.
	// The write views must close before ProcessPendingOperations, which reads both pending arrays.
	{
		const auto SceneInfos = Scene.PrimitiveData.SceneInfos.GetReadView();
		const auto Registrations = Extension->Registrations.GetReadView();
		auto PendingUpdateRW = Extension->PendingUpdatePrimitives.GetWriteView();
		auto PendingRemoveRW = Extension->PendingRemovePrimitives.GetWriteView();

		// The primitive stream is FPrimitiveSceneExtension's subscription.
		if (UE::StateStream::FRenderStateStreamConsumer* RenderConsumer = UE::StateStream::GetRenderConsumer(&Scene))
		{
			RenderConsumer->ForeachTaggedEntities<UE::StateStream::Primitive::FDistanceFieldTag>(
				[&Registrations, &PendingUpdateRW](const UE::StateStream::Primitive::FEntity&,
					const UE::StateStream::TRenderConsumerContext<UE::StateStream::Primitive::FEntity>& ConsumerContext)
			{
				const SceneData::FPrimitiveId ScenePrimitiveId = ConsumerContext.SceneDataId;
				if (Registrations.Contains(ScenePrimitiveId) && !Registrations[ScenePrimitiveId].InstanceIndices.IsEmpty())
				{
					PendingUpdateRW.MarkDirty(ScenePrimitiveId);
				}
			});
		}

		// Visibility toggles: wanted-and-unregistered re-adds, unwanted-and-registered removes, anything else is a no-op.
		auto IsDrawnFilter = Scene.PrimitiveData.MakeFilter()
			.Dirty(Scene.PrimitiveData.IsDrawnChanged);

		for (SceneData::FPrimitiveId ScenePrimitiveId : Scene.PrimitiveData.GetIdView(IsDrawnFilter))
		{
			if (Scene.PrimitiveData.DirtyState.IsAdded(ScenePrimitiveId))
			{
				continue;
			}

			const FPrimitiveSceneProxy* Proxy = SceneInfos[ScenePrimitiveId]->Proxy;

			const bool bWanted = FDistanceFieldSceneExtension::IncludePrimitiveInSceneData(Extension->bTrackAllPrimitives, Proxy)
				&& (Proxy->SupportsDistanceFieldRepresentation() || Proxy->SupportsHeightfieldRepresentation());
			const bool bRegistered = Registrations.Contains(ScenePrimitiveId) && !Registrations[ScenePrimitiveId].InstanceIndices.IsEmpty();

			if (bWanted && !bRegistered)
			{
				PendingUpdateRW.MarkDirty(ScenePrimitiveId);
			}
			else if (!bWanted && bRegistered)
			{
				PendingRemoveRW.MarkDirty(ScenePrimitiveId);
			}
		}

		// Instance reallocations invalidate the registration; in-place instance changes ride the Transforms dependency.
		// The remove keys off the registration so proxy-flag drift cannot strand an entry; the re-add keys off the proxy.
		auto ReallocFilter = Scene.PrimitiveData.MakeFilter()
			.Dirty(Scene.PrimitiveData.InstanceDataAllocations);

		const auto InstanceDataAllocations = Scene.PrimitiveData.InstanceDataAllocations.GetReadView();

		for (SceneData::FPrimitiveId ScenePrimitiveId : Scene.PrimitiveData.GetIdView(ReallocFilter))
		{
			if (Scene.PrimitiveData.DirtyState.IsAdded(ScenePrimitiveId))
			{
				continue;
			}

			// The DF data only uses instance count and offset, detect those changing.
			// TODO: an offset-only change could skip the remove+readd and instead patch the indices, ideally on the GPU.
			const FInstanceDataAllocation& Allocation = InstanceDataAllocations[ScenePrimitiveId];
			const FInstanceDataAllocation& PrevAllocation = InstanceDataAllocations.GetPreviousValue(ScenePrimitiveId);
			const bool bAllocationChanged = Allocation.InstanceSceneDataOffset != PrevAllocation.InstanceSceneDataOffset
				|| Allocation.NumInstanceSceneDataEntries != PrevAllocation.NumInstanceSceneDataEntries;

			if (!bAllocationChanged)
			{
				continue;
			}

			const FPrimitiveSceneProxy* Proxy = SceneInfos[ScenePrimitiveId]->Proxy;

			const bool bWanted = FDistanceFieldSceneExtension::IncludePrimitiveInSceneData(Extension->bTrackAllPrimitives, Proxy)
				&& (Proxy->SupportsDistanceFieldRepresentation() || Proxy->SupportsHeightfieldRepresentation());
			const bool bRegistered = Registrations.Contains(ScenePrimitiveId) && !Registrations[ScenePrimitiveId].InstanceIndices.IsEmpty();

			if (bRegistered)
			{
				PendingRemoveRW.MarkDirty(ScenePrimitiveId);
			}
			if (bWanted)
			{
				PendingUpdateRW.MarkDirty(ScenePrimitiveId);
			}
		}
	}

	// Consume all queued operations within the update window - EndUpdate clears the dirty masks.
	ProcessPendingOperations();
}


void FDistanceFieldSceneExtension::AddHeightFieldAtlasAllocations(FPrimitiveSceneInfo* InPrimitive)
{
	FPrimitiveSceneProxy* Proxy = InPrimitive->Proxy;

	UTexture2D* HeightAndNormal;
	UTexture2D* Visibility;
	FHeightfieldComponentDescription Desc(FMatrix::Identity, InPrimitive->GetInstanceSceneDataOffset());
	Proxy->GetHeightfieldRepresentation(HeightAndNormal, Visibility, Desc);
	GHeightFieldTextureAtlas.AddAllocation(HeightAndNormal);

	if (Visibility)
	{
		check(Desc.VisibilityChannel >= 0 && Desc.VisibilityChannel < 4);
		GHFVisibilityTextureAtlas.AddAllocation(Visibility, Desc.VisibilityChannel);
	}
}

void FDistanceFieldSceneExtension::RemoveHeightFieldAtlasAllocations(FPrimitiveSceneInfo* InPrimitive)
{
	FPrimitiveSceneProxy* Proxy = InPrimitive->Proxy;

	UTexture2D* HeightAndNormal;
	UTexture2D* Visibility;
	FHeightfieldComponentDescription Desc(FMatrix::Identity, InPrimitive->GetInstanceSceneDataOffset());
	Proxy->GetHeightfieldRepresentation(HeightAndNormal, Visibility, Desc);
	GHeightFieldTextureAtlas.RemoveAllocation(HeightAndNormal);

	if (Visibility)
	{
		GHFVisibilityTextureAtlas.RemoveAllocation(Visibility);
	}
}

void FDistanceFieldSceneExtension::VerifyIntegrity()
{
#if DO_CHECK
	for (int32 PrimitiveInstanceIndex = 0; PrimitiveInstanceIndex < PrimitiveInstanceMapping.Num(); PrimitiveInstanceIndex++)
	{
		const FPrimitiveAndInstance& PrimitiveAndInstance = PrimitiveInstanceMapping[PrimitiveInstanceIndex];
		check(PrimitiveAndInstance.ScenePrimitiveId.IsValid());

		const TConstArrayView<int32> InstanceIndices = GetPrimitiveInstanceIndices(PrimitiveAndInstance.ScenePrimitiveId);

		check(InstanceIndices.Num() > 0);
		check(InstanceIndices.IsValidIndex(PrimitiveAndInstance.InstanceIndex));

		const int32 InstanceIndex = InstanceIndices[PrimitiveAndInstance.InstanceIndex];
		check(InstanceIndex == PrimitiveInstanceIndex || InstanceIndex == -1);
	}
#endif
}
