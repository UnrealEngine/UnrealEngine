// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mesh/MassISMRenderStateHelper.h"

#include "InstancedStaticMeshComponentHelper.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "Mesh/MassEngineMeshUtils.h"
#include "NaniteSceneProxy.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "StateStream/StateStreamPrimitiveUtils.h"
#include "StaticMeshComponentLODInfo.h"

namespace UE::MassEngine::Mesh
{
	FMassElementBitSet MakeISMGroupComposition(const bool bWithMaterialOverrides, const bool bWithEditorMesh)
	{
		FMassElementBitSet Composition;
		Composition.Add<FTransformFragment>();
		Composition.Add<FMassVisualizationMeshFragment>();
		Composition.Add<FMassPrimitiveRenderStateFragment>();
		Composition.Add<FMassRenderPrimitiveFragment>();
		Composition.Add<FMassRenderISMFragment>();
		if (bWithMaterialOverrides)
		{
			Composition.Add<FMassOverrideMaterialsFragment>();
		}
#if WITH_EDITOR
		if (bWithEditorMesh)
		{
			Composition.Add<FMassEditorVisualizationFragment>();
		}
#else
		ensureMsgf(!bWithEditorMesh, TEXT("The editor visualization variant of the ISM group archetype exists in editor builds only"));
#endif // WITH_EDITOR
		return Composition;
	}

	FMassArchetypeHandle CreateISMGroupArchetype(FMassEntityManager& EntityManager, const bool bWithMaterialOverrides, const bool bWithEditorMesh)
	{
		static const FName DebugNames[] =
			{
				"RenderISM",
				"RenderISMwMaterialOverrides",
				"RenderISMwEditorMesh",
				"RenderISMwMaterialOverridesAndEditorMesh",
			};
		FMassArchetypeCreationParams CreationParams(DebugNames[(bWithMaterialOverrides ? 1 : 0) + (bWithEditorMesh ? 2 : 0)]);
		CreationParams.ChunkMemorySize = ISMGroupArchetypeChunkMemorySize;
		return EntityManager.CreateArchetype(MakeISMGroupComposition(bWithMaterialOverrides, bWithEditorMesh), CreationParams);
	}
}

FMassISMRenderStateHelper::FMassISMRenderStateHelper(const FMassEntityHandle InEntityHandle, const TNotNull<FMassEntityManager*> InEntityManager, const FMassRenderPrimitiveFragment& RenderPrimitiveFragment, const FMassOverrideMaterialsFragment* OverrideMaterialsFragment, const FMassRenderISMFragment& RenderStaticMeshFragment)
	: Super(InEntityHandle, InEntityManager, RenderPrimitiveFragment, OverrideMaterialsFragment)
{
}

void FMassISMRenderStateHelper::ResetSceneProxyDescUnsupportedProperties()
{
	Super::ResetSceneProxyDescUnsupportedProperties();

	// Mutable on purpose: the desc is written below; a const fragment binding would only mask the mutation (TSharedPtr does not propagate const).
	FMassRenderISMFragment& RenderISMFragment = GetMutableRenderISMFragment();

	checkf(RenderISMFragment.InstancedStaticMeshSceneProxyDesc, TEXT("Expecting a valid scene proxy desc"));
	RenderISMFragment.InstancedStaticMeshSceneProxyDesc->InstanceDataSceneProxy = nullptr;
#if WITH_EDITOR
	RenderISMFragment.InstancedStaticMeshSceneProxyDesc->bHasSelectedInstances = false;
#endif// WITH_EDITOR 
}

TSharedPtr<FMassMutableInstanceDataSceneProxy, ESPMode::ThreadSafe>& FMassISMRenderStateHelper::BuildInstanceData()
{
	FInstanceSceneDataBuffers InstanceSceneDataBuffers{};
	const FInstanceSceneDataBuffers::FAccessTag AccessTag(PointerHash(this));
	const auto View = InstanceSceneDataBuffers.BeginWriteAccess(AccessTag);

	// PrimitiveLocalToWorld
	InstanceSceneDataBuffers.SetPrimitiveLocalToWorld(GetRenderMatrix(), AccessTag);

	// InstanceLocalBounds
	const FPrimitiveMaterialPropertyDescriptor PrimitiveMaterialDesc = GetUsedMaterialPropertyDesc(GetScene()->GetShaderPlatform());
	const float LocalAbsMaxDisplacement = FMath::Max(-PrimitiveMaterialDesc.MinMaxMaterialDisplacement.X, PrimitiveMaterialDesc.MinMaxMaterialDisplacement.Y) + PrimitiveMaterialDesc.MaxWorldPositionOffsetDisplacement;
	const FVector3f PadExtent = FISMCInstanceDataSceneProxy::GetLocalBoundsPadExtent(View.PrimitiveToRelativeWorld, LocalAbsMaxDisplacement);
	FRenderBounds InstanceLocalBounds = GetStaticMesh()->GetBounds();
	InstanceLocalBounds.Min -= PadExtent;
	InstanceLocalBounds.Max += PadExtent;
	check(!View.Flags.bHasPerInstanceLocalBounds);
	View.InstanceLocalBounds.Add(InstanceLocalBounds);

	const FMassRenderISMFragment& RenderISMFragment = GetRenderISMFragment();

	// LocalToPrimitiveRelativeWorld
	View.InstanceToPrimitiveRelative.Reserve(RenderISMFragment.PerInstanceSMData.Num());
	for (const auto& SM : RenderISMFragment.PerInstanceSMData)
	{
		FRenderTransform InstanceToPrimitive = SM.Transform;
		FRenderTransform LocalToPrimitiveRelativeWorld = InstanceToPrimitive * View.PrimitiveToRelativeWorld;
		LocalToPrimitiveRelativeWorld.Orthogonalize();
		View.InstanceToPrimitiveRelative.Add(LocalToPrimitiveRelativeWorld);
	}

	// InstanceCustomData
	View.InstanceCustomData = RenderISMFragment.PerInstanceSMCustomData;
	View.NumCustomDataFloats = RenderISMFragment.PerInstanceSMCustomData.Num() && RenderISMFragment.PerInstanceSMData.Num() ? RenderISMFragment.PerInstanceSMCustomData.Num() / RenderISMFragment.PerInstanceSMData.Num() : 0;
	View.Flags.bHasPerInstanceCustomData = PrimitiveMaterialDesc.bAnyMaterialHasPerInstanceCustomData && View.NumCustomDataFloats != 0;
	if (!View.Flags.bHasPerInstanceCustomData)
	{
		View.NumCustomDataFloats = 0;
		View.InstanceCustomData.Reset();
	}

	// InstanceRandomIDs
	View.Flags.bHasPerInstanceRandom = PrimitiveMaterialDesc.bAnyMaterialHasPerInstanceRandom && (RenderISMFragment.PerInstanceSMData.Num() > 0);
	if (View.Flags.bHasPerInstanceRandom)
	{
		UE::MassEngine::Mesh::BuildInstanceRandomIDs(RenderISMFragment, View.InstanceRandomIDs);
	}

#if WITH_EDITOR
	// Hit proxies
	if (RenderISMFragment.PerInstanceHitProxy.Num())
	{
		const FMassEditorVisualizationFragment* EditorMeshFragment = GetEditorMeshFragment();
		const bool bSelected = EditorMeshFragment ? EditorMeshFragment->bShouldRenderSelected : false;

		View.Flags.bHasPerInstanceEditorData = true;
		View.InstanceEditorData.Reserve(RenderISMFragment.PerInstanceHitProxy.Num());
		for (const HHitProxy* HitProxy : RenderISMFragment.PerInstanceHitProxy)
		{
			// Tombstoned slots carry a nulled hit proxy but must still occupy their ordinal so the editor data stays aligned with the instance buffer.
			View.InstanceEditorData.Add(HitProxy ? FInstanceEditorData::Pack(HitProxy->Id.GetColor(), bSelected) : FInstanceEditorData::Pack(FColor(EForceInit::ForceInitToZero), false));
		}
	}
#endif // WITH_EDITOR
	InstanceSceneDataBuffers.EndWriteAccess(AccessTag);
	InstanceSceneDataBuffers.ValidateData();

	DataProxy = MakeShared<FMassMutableInstanceDataSceneProxy, ESPMode::ThreadSafe>(MoveTemp(InstanceSceneDataBuffers));
	return DataProxy;
}

void FMassISMRenderStateHelper::UpdateInstances()
{
	// Mutation must happen on the render thread: BeginWriteAccess from the game thread races FGPUScene::UploadGeneral,
	// whose GetInstanceDataHeader trips ValidateAccess while our writer tag is live (mirrors InstanceDataUpdateUtils).
	FSceneInterface* Scene = GetScene();
	checkf(Scene, TEXT("Expecting a scene if UpdateInstances is called"));

	if (GetSceneProxy() == nullptr || !DataProxy.IsValid())
	{
		return;
	}

	// Snapshot on the game thread so the render command cannot read fragments while they are being mutated.
	// Flattening the TSparseArray is safe only because tombstones stay in place, keeping sparse-iteration order equal to the slot index.
	const FMassRenderISMFragment& RenderISMFragment = GetRenderISMFragment();
	TArray<FInstancedStaticMeshInstanceData> SnapshotInstanceData;
	SnapshotInstanceData.Reserve(RenderISMFragment.PerInstanceSMData.Num());
	for (const FInstancedStaticMeshInstanceData& SM : RenderISMFragment.PerInstanceSMData)
	{
		SnapshotInstanceData.Add(SM);
	}
	const FMatrix SnapshotRenderMatrix = GetRenderMatrix();

#if WITH_EDITOR
	// Editor data travels with the transforms, or a slot whose hit proxy was nulled by a tombstone stays pickable as the removed instance.
	// Packed here because hit proxies are game-thread objects; left empty when the group has none, which tells the render command to skip them.
	TArray<uint32> SnapshotInstanceEditorData;
	if (RenderISMFragment.PerInstanceHitProxy.Num() > 0)
	{
		const FMassEditorVisualizationFragment* EditorMeshFragment = GetEditorMeshFragment();
		const bool bSelected = EditorMeshFragment ? EditorMeshFragment->bShouldRenderSelected : false;

		SnapshotInstanceEditorData.Reserve(RenderISMFragment.PerInstanceHitProxy.Num());
		for (const HHitProxy* HitProxy : RenderISMFragment.PerInstanceHitProxy)
		{
			SnapshotInstanceEditorData.Add(HitProxy ? FInstanceEditorData::Pack(HitProxy->Id.GetColor(), bSelected) : FInstanceEditorData::Pack(FColor(EForceInit::ForceInitToZero), false));
		}
	}
#endif // WITH_EDITOR

	// Capture the proxy by TSharedPtr so it lives at least until the RT lambda runs even if the
	// helper or the underlying entity goes away in the meantime.
	TSharedPtr<FMassMutableInstanceDataSceneProxy, ESPMode::ThreadSafe> SnapshotDataProxy = DataProxy;

	ENQUEUE_RENDER_COMMAND(MassISMUpdateInstances)(
		[SnapshotDataProxy = MoveTemp(SnapshotDataProxy),
		 SnapshotInstanceData = MoveTemp(SnapshotInstanceData),
#if WITH_EDITOR
		 SnapshotInstanceEditorData = MoveTemp(SnapshotInstanceEditorData),
#endif // WITH_EDITOR
		 SnapshotRenderMatrix](FRHICommandList& /*RHICmdList*/) mutable
		{
			FInstanceSceneDataBuffers& Buffers = SnapshotDataProxy->GetMutableInstanceSceneDataBuffers();

			const FInstanceSceneDataBuffers::FAccessTag AccessTag(PointerHash(SnapshotDataProxy.Get()));
			const FInstanceSceneDataBuffers::FWriteView View = Buffers.BeginWriteAccess(AccessTag);

			Buffers.SetPrimitiveLocalToWorld(SnapshotRenderMatrix, AccessTag);

			View.InstanceToPrimitiveRelative.Reset(SnapshotInstanceData.Num());
			for (const FInstancedStaticMeshInstanceData& SM : SnapshotInstanceData)
			{
				FRenderTransform InstanceToPrimitive = SM.Transform;
				FRenderTransform LocalToPrimitiveRelativeWorld = InstanceToPrimitive * View.PrimitiveToRelativeWorld;
				LocalToPrimitiveRelativeWorld.Orthogonalize();
				View.InstanceToPrimitiveRelative.Add(LocalToPrimitiveRelativeWorld);
			}

#if WITH_EDITOR
			if (SnapshotInstanceEditorData.Num() > 0)
			{
				View.InstanceEditorData = MoveTemp(SnapshotInstanceEditorData);
			}
#endif // WITH_EDITOR

			Buffers.EndWriteAccess(AccessTag);
			Buffers.ValidateData();
		});

	// Notify the renderer that instance data changed. UpdatePrimitiveInstances enqueues its work
	// after the mutation command above, so the GPU re-upload reads post-mutation buffers.
	FPrimitiveSceneDesc Desc = BuildSceneDesc();
	UE::StateStream::Primitive::UpdatePrimitiveInstances(*Scene, &Desc);
}

FPrimitiveSceneProxy* FMassISMRenderStateHelper::CreateStaticMeshSceneProxy(const Nanite::FMaterialAudit& NaniteMaterials, const bool bCreateNanite)
{
	const FMassRenderISMFragment& RenderISMFragment = GetRenderISMFragment();

	check(GetWorld());
	check(RenderISMFragment.InstancedStaticMeshSceneProxyDesc);
	check(RenderISMFragment.InstancedStaticMeshSceneProxyDesc->Scene);
	check(RenderISMFragment.PerInstanceSMData.Num() > 0);

	RenderISMFragment.InstancedStaticMeshSceneProxyDesc->InstanceDataSceneProxy = BuildInstanceData();
	if (bCreateNanite)
	{
		PrimitiveSceneData.SceneProxy = ::new Nanite::FSceneProxy(NaniteMaterials, *RenderISMFragment.InstancedStaticMeshSceneProxyDesc);
	}
	else
	{
		PrimitiveSceneData.SceneProxy = ::new FInstancedStaticMeshSceneProxy(*RenderISMFragment.InstancedStaticMeshSceneProxyDesc, RenderISMFragment.InstancedStaticMeshSceneProxyDesc->FeatureLevel);
	}
	return PrimitiveSceneData.SceneProxy;
}

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
void FMassISMRenderStateHelper::CollectPSOPrecacheData(const FPSOPrecacheParams& BasePrecachePSOParams, FMaterialInterfacePSOPrecacheParamsList& OutParams)
{
	// The engine template reads Component.LODData directly; keep it in the always-empty state LODData documents.
	LODData.Reset();
	FInstancedStaticMeshComponentHelper::CollectPSOPrecacheData(*this, BasePrecachePSOParams, OutParams);
}
#endif


const FMassRenderISMFragment& FMassISMRenderStateHelper::GetRenderISMFragment() const
{
	return GetEntityManager().GetFragmentDataChecked<FMassRenderISMFragment>(EntityHandle);
}

FMassRenderISMFragment& FMassISMRenderStateHelper::GetMutableRenderISMFragment()
{
	return GetEntityManager().GetFragmentDataChecked<FMassRenderISMFragment>(EntityHandle);
}

EMassRenderStatePreCreateResult FMassISMRenderStateHelper::PreCreateRenderState()
{
	if (GetRenderISMFragment().NumLiveInstances == 0)
	{
		return EMassRenderStatePreCreateResult::NothingToPresent;
	}
	return Super::PreCreateRenderState();
}

EMassRenderStateCreateResult FMassISMRenderStateHelper::CreatePrimitiveRenderState(FMassCreateRenderStateContext& Context)
{
	// This covers proxy creation only.
	// UpdateInstances is owned by UMassDirtyRenderISMInstanceProcessor's drain, which refreshes on the line before it.
	// A group move refreshes in RefreshFromFragments before the base publishes the transform.
	// The world bounds sit where the group is rendered.
	const FTransform RenderTransform = GetTransform();
	const FMassRenderISMFragment& RenderISMFragment = GetRenderISMFragment();
	FMassRenderPrimitiveFragment& RenderPrimitiveFragment = GetMutableRenderPrimitiveFragment();
	if (RenderISMFragment.bBoundsAuthored)
	{
		RenderPrimitiveFragment.WorldBounds = RenderPrimitiveFragment.LocalBounds.TransformBy(RenderTransform);
	}
	else
	{
		UE::MassEngine::Mesh::CalculateInstancedStaticMeshBounds(FTransformFragment(RenderTransform), RenderISMFragment, RenderPrimitiveFragment.LocalBounds
			, RenderPrimitiveFragment.WorldBounds);
	}

	return Super::CreatePrimitiveRenderState(Context);
}

void FMassISMRenderStateHelper::RefreshFromFragments(const EMassRenderStateChange Changes, const FMassEntityView& EntityView, const FTransform& RenderTransform
	, FMassRenderPrimitiveFragment& RenderPrimitiveFragment)
{
	if (!EnumHasAnyFlags(Changes, EMassRenderStateChange::Transform))
	{
		return;
	}

	const FMassRenderISMFragment& RenderISMFragment = EntityView.GetFragmentData<FMassRenderISMFragment>();
	if (RenderISMFragment.NumLiveInstances == 0)
	{
		// An emptied group has its destroy queued, so its bounds no longer matter.
		return;
	}

	// Refreshed before UpdateInstances and the base's UpdateTransform, which both publish the bounds from the primitive fragment.
	// A move leaves the group-local bounds alone, so the world bounds are the local ones carried over rather than a walk of every instance.
	RenderPrimitiveFragment.WorldBounds = RenderPrimitiveFragment.LocalBounds.TransformBy(RenderTransform);

	// Skipped without a live proxy, as in the base UpdateTransform.
	// The next create pass builds one from the fragments as they stand.
	if (IsRenderStateCreated())
	{
		UpdateInstances();
	}
}

UMaterialInterface* FMassISMRenderStateHelper::GetOverlayMaterial() const
{
	// Read from the fragment rather than the desc: PSO precaching queries it before a proxy build fills the desc.
	const FMassOverrideMaterialsFragment* OverrideMaterialsFragment = GetOverrideMaterialsFragment();
	return OverrideMaterialsFragment ? OverrideMaterialsFragment->OverlayMaterial.Get() : nullptr;
}

void FMassISMRenderStateHelper::InitializeSceneProxyDescDynamicProperties()
{
	FStaticMeshSceneProxyDesc& SceneProxyDesc = GetStaticMeshSceneProxyDesc();
	SceneProxyDesc.OverlayMaterial = GetOverlayMaterial();

	FMassBaseStaticMeshRenderStateHelper::InitializeSceneProxyDescDynamicProperties();

#if WITH_EDITOR
	const FMassRenderISMFragment& RenderISMFragment = GetRenderISMFragment();
	SceneProxyDesc.bHasPerInstanceHitProxies = RenderISMFragment.PerInstanceHitProxy.Num() > 0;
#endif // WITH_EDITOR
}

FPrimitiveSceneProxyDesc& FMassISMRenderStateHelper::GetSceneProxyDesc()
{
	return GetStaticMeshSceneProxyDesc();
}

const FPrimitiveSceneProxyDesc& FMassISMRenderStateHelper::GetSceneProxyDesc() const
{
	return GetStaticMeshSceneProxyDesc();
}

FStaticMeshSceneProxyDesc& FMassISMRenderStateHelper::GetStaticMeshSceneProxyDesc()
{
	// Mutable getter: this overload hands out write access to the desc, so resolve the fragment mutably rather than laundering through a const binding.
	FMassRenderISMFragment& RenderISMFragment = GetMutableRenderISMFragment();
	checkf(RenderISMFragment.InstancedStaticMeshSceneProxyDesc, TEXT("Expecting a valid scene proxy desc"));
	return *RenderISMFragment.InstancedStaticMeshSceneProxyDesc;
}

const FStaticMeshSceneProxyDesc& FMassISMRenderStateHelper::GetStaticMeshSceneProxyDesc() const
{
	const FMassRenderISMFragment& RenderISMFragment = GetRenderISMFragment();
	checkf(RenderISMFragment.InstancedStaticMeshSceneProxyDesc, TEXT("Expecting a valid scene proxy desc"));
	return *RenderISMFragment.InstancedStaticMeshSceneProxyDesc;
}

int32 FMassISMRenderStateHelper::GetEntitySourceTypeId() const
{
	return UE::StateStream::GetSourceTypeId<FMassISMRenderStateHelper>();
}
