// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshEntityComponentImpl.h"

#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementVisibilityColumns.h"
#include "EntityTypedElementSupport.h"
#include "ExecutionEngine.h"
#include "MeshComponentHelper.h"
#include "MeshEntityComponent.h"
#include "ObjectCacheEventSink.h"
#include "PrimitiveSceneProxyDesc.h"
#include "SceneInterface.h"
#include "TransformEntityComponent.h"
#include "PSOPrecacheMaterial.h"
#include "ContentStreaming.h"
#include "Engine/StaticMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshEntityComponentImpl)

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
bool bGEnableMeshComponentPSOSupport = true;
FAutoConsoleVariableRef CVarEnableVerseParameterizedMeshReflection(
	TEXT("SceneGraph.EnableMeshComponentPSOSupport"),
	bGEnableMeshComponentPSOSupport,
	TEXT("Enable PSO support for scene graph mesh components (true/false)")
);
#endif

//----------------------------------------------------------------------//
// HEntityComponentHitProxy
//----------------------------------------------------------------------//
struct HEntityComponentHitProxy : public HHitProxy
{
	DECLARE_HIT_PROXY();

	HEntityComponentHitProxy(verse::component* InComponent) :
		HHitProxy(HPP_World),
		Component(InComponent)
	{
	}

	HEntityComponentHitProxy(verse::component* InComponent, int32 InMaterialIndex, int32 InSectionIndex) :
		HHitProxy(HPP_World),
		Component(InComponent),
		SectionIndex(InSectionIndex),
		MaterialIndex(InMaterialIndex)
	{
	}

	verse::component* Component = nullptr;
	int32 SectionIndex = -1;
	int32 MaterialIndex = -1;

	virtual bool AlwaysAllowsTranslucentPrimitives() const override
	{
		return false;
	}

	virtual FTypedElementHandle GetElementHandle() const override
	{
#if WITH_EDITOR
		if (Component)
		{
			if (verse::entity* Entity = Component->GetEntity())
			{
				return UE::EntityTypedElementSupport::AcquireTypedElementHandle(Entity, true);
			}

		}
#endif	// WITH_EDITOR
		return FTypedElementHandle();
	}

	virtual EMouseCursor::Type GetMouseCursor() override
	{
		return EMouseCursor::Crosshairs;
	}
};

IMPLEMENT_HIT_PROXY(HEntityComponentHitProxy, HHitProxy);

//----------------------------------------------------------------------//
// UMeshEntityComponentImpl
//----------------------------------------------------------------------//

bool UMeshEntityComponentImpl::IsAddedToWorld()
{
	return ProxyState != ProxyCreationState::None;
}

void UMeshEntityComponentImpl::BeginDestroy()
{
	if (StreamingState.IsAttachedToStreamingManager())
	{
		IStreamingManager::Get().NotifyPrimitiveDetached(this);
	}

	Super::BeginDestroy();

#if WITH_EDITOR
	FObjectCacheEventSink::NotifyRenderStateChanged_Concurrent(this);
#endif

	// If we're still attached we must wait for on render command fence to run,
	// this'll indicates the scene primitive has been fully removed and there's no
	// hazard left with the shared data in FPrimitiveSceneData
	//
	// A more efficient implementation would take care of this by batching removals
	// and protecting all of them with a shared fence and avoid the busy wait by
	// using IsFenceComplete() in a periodically run system update function.

	// Use a fence to keep track of when the rendering thread executes this scene detachment.
	RenderCommandFence.BeginFence();
}

bool UMeshEntityComponentImpl::IsReadyForFinishDestroy()
{
	const bool bSuperIsReady = Super::IsReadyForFinishDestroy();
	// Don't allow the component to the purged until its pending scene detachments have completed.
	return bSuperIsReady && RenderCommandFence.IsFenceComplete() && (PrimitiveSceneData.AttachmentCounter.GetValue() == 0);
}

void UMeshEntityComponentImpl::FinishDestroy()
{
	// The detach fence has cleared so we better not be attached to the scene.
	check(PrimitiveSceneData.AttachmentCounter.GetValue() == 0);
	Super::FinishDestroy();
}

void UMeshEntityComponentImpl::RegisterRenderProxyUpdate()
{
	UWorldExecutionSubsystem* ExecutionSubSystem = UWorld::GetSubsystem<UWorldExecutionSubsystem>(GetWorldChecked());
	if (ensure(ExecutionSubSystem))
	{
		UpdateRenderProxySignal = ExecutionSubSystem->GetEndFrame()->RegisterSyncNode(FName("RenderProxyUpdate"), true);
		RenderProxyUpdate = ExecutionSubSystem->GetEndFrame()->RegisterObject(this, &UMeshEntityComponentImpl::UpdateRenderProxy, FUpdateDependencies{ {}, {UpdateRenderProxySignal}, {} });
	}
}

void UMeshEntityComponentImpl::AddToWorld()
{
	RegisterRenderProxyUpdate();

	check(ProxyState == ProxyCreationState::None);
	check(!PrimitiveSceneData.SceneProxy);

	if (UObject* Asset = GetUEAsset())
	{
		ProxyState = ProxyCreationState::Pending;
		CreateRenderState(nullptr);
		ProxyState = ProxyCreationState::Created;

		//@todo-ec: Add to texture streaming manager
	}
}

void UMeshEntityComponentImpl::RemoveFromWorld()
{
	DestroyRenderState();

	if (StreamingState.IsAttachedToStreamingManager())
	{
		IStreamingManager::Get().NotifyPrimitiveDetached(this);
	}

	ProxyState = ProxyCreationState::None;

	UnregisterRenderProxyUpdate();
}

void UMeshEntityComponentImpl::BeginSimulation()
{
}

void UMeshEntityComponentImpl::EndSimulation()
{
}

void UMeshEntityComponentImpl::UnregisterRenderProxyUpdate()
{
	FExecutionManager::Get().Unregister(RenderProxyUpdate);
	FExecutionManager::Get().Unregister(UpdateRenderProxySignal);
}

void UMeshEntityComponentImpl::SignalRenderProxyUpdate()
{
	if (IsAddedToWorld() && UpdateRenderProxySignal.IsConnected())
	{
		FExecutionManager::Get().Signal(UpdateRenderProxySignal);
	}
}

TNotNull<UWorld*> UMeshEntityComponentImpl::GetWorldChecked() const
{
	UWorld* WorldPtr = GetWorld();
	check(WorldPtr);
	return WorldPtr;
}

verse::entity* UMeshEntityComponentImpl::GetEntity() const
{
	verse::mesh_component* MeshComponent = GetMeshComponent();
	return MeshComponent ? MeshComponent->GetEntity() : nullptr;
}

UObject* UMeshEntityComponentImpl::GetUEAsset() const
{
	verse::mesh_component* MeshComponent = GetMeshComponent();
	return MeshComponent ? MeshComponent->GetUEAsset() : nullptr;
}

IInterface_AsyncCompilation* UMeshEntityComponentImpl::GetAsyncCompilationInterface() const
{
	verse::mesh_component* MeshComponent = GetMeshComponent();
	return MeshComponent ? Cast<IInterface_AsyncCompilation>(MeshComponent->GetUEAsset()) : nullptr;
}

FMatrix UMeshEntityComponentImpl::GetRenderMatrix() const
{
	return GetRenderTransform().ToMatrixWithScale();
}

FTransform UMeshEntityComponentImpl::GetRenderTransform() const
{
	// Return RenderTransformOverride if set, otherwise return GetTransform().
	return RenderTransformOverride.Get(GetTransform());
}

void UMeshEntityComponentImpl::SetRenderTransformOverride(const FTransform& InWorld)
{
	RenderTransformOverride = InWorld;
	bRenderTransformDirty = true;
	SignalRenderProxyUpdate();
}

void UMeshEntityComponentImpl::ClearRenderTransformOverride()
{
	if (RenderTransformOverride.IsSet())
	{
		RenderTransformOverride.Reset();
		bRenderTransformDirty = true;
		SignalRenderProxyUpdate();
	}
}

bool UMeshEntityComponentImpl::GetVisibleInGame() const
{
	verse::mesh_component* MeshComponent = GetMeshComponent();
	if (IsValid(MeshComponent) == false)
	{
		return false;
	}

	if (MeshComponent->GetHiddenInGame())
	{
		return false;
	}

	return MeshComponent->IsVisible();
}

bool UMeshEntityComponentImpl::GetVisibleInEditor() const
{
	verse::mesh_component* MeshComponent = GetMeshComponent();
	if (IsValid(MeshComponent) == false)
	{
		return false;
	}

#if WITH_EDITOR
	if (IsHiddenInEditor())
	{
		return false;
	}
#endif // WITH_EDITOR

	return MeshComponent->IsVisible();
}

void UMeshEntityComponentImpl::UpdateRenderProxy(float DeltaTime)
{
	if (bRenderStateDirty)
	{
		// Full renderstate recreation
		RecreateRenderState();
		check(!bRenderStateDirty);
		check(!bRenderTransformDirty);
	}
	else
	{
		// Piecewise renderstate updates
		if (bRenderTransformDirty)
		{
			const FTransform Transform = GetRenderTransform();
			PrimitiveSceneDesc.Bounds = ComputeBounds(Transform);
			PrimitiveSceneDesc.LocalBounds = ComputeLocalBounds();
			PrimitiveSceneDesc.RenderMatrix = Transform.ToMatrixWithScale();
			PrimitiveSceneDesc.AttachmentRootPosition = Transform.GetLocation();

			GetWorldChecked()->Scene->UpdatePrimitiveTransform(&PrimitiveSceneDesc);
			bRenderTransformDirty = false;
		}
	}
}

FPrimitiveSceneProxyDesc& UMeshEntityComponentImpl::GetSceneProxyDesc()
{
	static FPrimitiveSceneProxyDesc Dummy;
	checkNoEntry();
	return Dummy;
}

const FPrimitiveSceneProxyDesc& UMeshEntityComponentImpl::GetSceneProxyDesc() const
{
	return const_cast<UMeshEntityComponentImpl*>(this)->GetSceneProxyDesc();
}

void UMeshEntityComponentImpl::FlushCustomPrimitiveDataToScene()
{
	if (FSceneInterface* Scene = GetScene())
	{
		Scene->UpdateCustomPrimitiveData(&PrimitiveSceneDesc, CustomPrimitiveData);
	}
}

void UMeshEntityComponentImpl::ResetSceneProxyDescUnsupportedProperties()
{
	// Properties that will be initialized by InitializeSceneProxyDescDynamicProperties
	FPrimitiveSceneProxyDesc& SceneProxyDesc = GetSceneProxyDesc();
	SceneProxyDesc.ComponentId = FPrimitiveComponentId();
	SceneProxyDesc.StatId = TStatId();
	SceneProxyDesc.Owner = nullptr;
	SceneProxyDesc.World = nullptr;
	SceneProxyDesc.CustomPrimitiveData = nullptr;
	SceneProxyDesc.Scene = nullptr;
	SceneProxyDesc.PrimitiveComponentInterface = nullptr;
	SceneProxyDesc.FeatureLevel = ERHIFeatureLevel::Num;
	SceneProxyDesc.RuntimeVirtualTextures = TArrayView<URuntimeVirtualTexture*>();
	SceneProxyDesc.bIsVisible = false;
	SceneProxyDesc.bUsePSOPrecacheFallbackMaterial = false;
#if MESH_DRAW_COMMAND_STATS
	SceneProxyDesc.MeshDrawCommandStatsCategory = NAME_None;
#endif
}

void UMeshEntityComponentImpl::InitializeSceneProxyDescDynamicProperties()
{
	check(GetWorld());
	check(GetScene());

#if WITH_EDITOR
	ResetSceneProxyDescUnsupportedProperties();
#endif

	FPrimitiveSceneProxyDesc& SceneProxyDesc = GetSceneProxyDesc();
	SceneProxyDesc.ComponentId = PrimitiveSceneData.PrimitiveSceneId;
	UObject const* AdditionalStatObjectPtr = GetUEAsset();
	SceneProxyDesc.StatId = AdditionalStatObjectPtr ? AdditionalStatObjectPtr->GetStatID(true) : TStatId();
	SceneProxyDesc.Owner = this;
#if !WITH_STATE_STREAM
	SceneProxyDesc.World = GetWorld();
#endif
	SceneProxyDesc.CustomPrimitiveData = &CustomPrimitiveData;
	SceneProxyDesc.Scene = GetScene();
#if WITH_EDITOR
	SceneProxyDesc.PrimitiveComponentInterface = this;
#endif
	SceneProxyDesc.FeatureLevel = SceneProxyDesc.Scene->GetFeatureLevel();
	SceneProxyDesc.bUsePSOPrecacheFallbackMaterial = UsePSOPrecacheFallbackMaterial();
#if MESH_DRAW_COMMAND_STATS
	SceneProxyDesc.MeshDrawCommandStatsCategory = GetMeshDrawCommandStatsCategory();
#endif

#if WITH_EDITOR
	SceneProxyDesc.bShouldRenderSelected = bRenderAsSelected;
	SceneProxyDesc.bSelected = bRenderAsSelected;
	SceneProxyDesc.bIndividuallySelected = false;
	SceneProxyDesc.bIsHiddenEd = !GetVisibleInEditor();
	SceneProxyDesc.bIsVisibleEditor = GetVisibleInEditor();
	SceneProxyDesc.bLevelInstanceEditingState = bLevelInstanceEditingState;
#endif

	SceneProxyDesc.bIsVisible = GetVisibleInGame();

	/////////////////////////////////////////////////////////////////////////////////
	// FN1 Internal Extensions BEGIN

	verse::mesh_component* MeshComponent = GetMeshComponent();
	SceneProxyDesc.TranslucencySortPriority = MeshComponent->GetTranslucencySortPriority();
	SceneProxyDesc.CastShadow = MeshComponent->GetCastShadow();
	SceneProxyDesc.bCastShadowAsTwoSided = MeshComponent->GetCastShadowAsTwoSided();
	SceneProxyDesc.bCastHiddenShadow = MeshComponent->GetCastHiddenShadow();
	SceneProxyDesc.bCastFarShadow = MeshComponent->GetCastFarShadow();
	SceneProxyDesc.bCastInsetShadow = MeshComponent->GetCastInsetShadow();
	SceneProxyDesc.bCastContactShadow = MeshComponent->GetCastContactShadow();
	SceneProxyDesc.bAffectDynamicIndirectLighting = MeshComponent->GetAffectDynamicIndirectLighting();
	SceneProxyDesc.bAffectIndirectLightingWhileHidden = MeshComponent->GetAffectIndirectLightingWhileHidden();
	SceneProxyDesc.bReceivesDecals = MeshComponent->GetReceivesDecals();
	SceneProxyDesc.bRenderCustomDepth = MeshComponent->GetRenderCustomDepth();
	SceneProxyDesc.CustomDepthStencilValue = MeshComponent->GetCustomDepthStencilValue();
	SceneProxyDesc.LightingChannels = MeshComponent->GetLightingChannels();
	SceneProxyDesc.bVisibleInReflections = MeshComponent->GetVisibleInReflections();

	if (MeshComponent->GetNeverDistanceCull())
	{
		SceneProxyDesc.CachedMaxDrawDistance = 0.0f;
	}

	// FN1 Internal Extensions END
	/////////////////////////////////////////////////////////////////////////////////
}

void UMeshEntityComponentImpl::OnVisualPropertyChanged()
{
	MarkRenderStateDirty();
}

TConstArrayView<TObjectPtr<UMaterialInterface>> UMeshEntityComponentImpl::GetOverrideMaterials() const
{
	return OverrideMaterials;
}

#if MESH_DRAW_COMMAND_STATS
void UMeshEntityComponentImpl::SetMeshDrawCommandStatsCategory(FName InCategory)
{
	if (MeshDrawCommandStatsCategory != InCategory)
	{
		MeshDrawCommandStatsCategory = InCategory;
		MarkRenderStateDirty();
	}
}

FName UMeshEntityComponentImpl::GetMeshDrawCommandStatsCategory() const
{
	static const FName NAME_UMeshEntityComponentImpl("UMeshEntityComponentImpl");
	return MeshDrawCommandStatsCategory.IsNone() ? NAME_UMeshEntityComponentImpl : MeshDrawCommandStatsCategory;
}
#endif // MESH_DRAW_COMMAND_STATS

void UMeshEntityComponentImpl::BuildSceneDesc()
{
	FPrimitiveSceneProxyDesc& SceneProxyDesc = GetSceneProxyDesc();
	PrimitiveSceneDesc.ProxyDesc = &SceneProxyDesc;
	PrimitiveSceneDesc.PrimitiveComponentInterface = this;
	PrimitiveSceneDesc.PrimitiveSceneData = &PrimitiveSceneData;
	PrimitiveSceneDesc.SceneProxy = nullptr;
	PrimitiveSceneDesc.PrimitiveUObject = this;
	const FTransform Transform = GetRenderTransform();
	PrimitiveSceneDesc.RenderMatrix = Transform.ToMatrixWithScale();
	PrimitiveSceneDesc.AttachmentRootPosition = Transform.GetTranslation();
	PrimitiveSceneDesc.Bounds = ComputeBounds(Transform);
	PrimitiveSceneDesc.LocalBounds = ComputeLocalBounds();
	PrimitiveSceneDesc.Mobility = SceneProxyDesc.Mobility;
}

void UMeshEntityComponentImpl::RecreateRenderState()
{
	if ((GetAsyncCompilationInterface() && GetAsyncCompilationInterface()->IsCompiling()) || (ProxyState == ProxyCreationState::Creating))
	{
		return;
	}

	DestroyRenderState();

	if (ProxyState == ProxyCreationState::Pending && ShouldCreateRenderState())
	{
		CreateRenderState(nullptr);
	}
}

void UMeshEntityComponentImpl::UpdateMeshTransform(float DeltaTime)
{
	bRenderTransformDirty = true;
	SignalRenderProxyUpdate();
}

#if WITH_EDITOR

void UMeshEntityComponentImpl::SetRenderAsSelected(bool bInSelected)
{
	if (bRenderAsSelected != bInSelected)
	{
		bRenderAsSelected = bInSelected;

		if (PrimitiveSceneData.SceneProxy)
		{
			PrimitiveSceneData.SceneProxy->SetSelection_GameThread(bRenderAsSelected);
		}
	}
}

void UMeshEntityComponentImpl::SetLevelInstanceEditingState(bool bInLevelInstanceEditingState)
{
	if (bLevelInstanceEditingState != bInLevelInstanceEditingState)
	{
		bLevelInstanceEditingState = bInLevelInstanceEditingState;

		if (PrimitiveSceneData.SceneProxy)
		{
			PrimitiveSceneData.SceneProxy->SetLevelInstanceEditingState_GameThread(bInLevelInstanceEditingState);
		}
	}
}

void UMeshEntityComponentImpl::SetHiddenInEditor(bool bHidden)
{
	// The actual state is already set on the TEDS row for the component so we just have to mark the render state as dirty here
	// This function should only be called by a TEDS processor when the state actually changes so we don't need to check
	MarkRenderStateDirty();
}

bool UMeshEntityComponentImpl::IsHiddenInEditor() const
{
	using namespace UE::Editor::DataStorage;
	
	// The visibility is stored on the component row in TEDS, so grab it from there directly
	const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
	const ICompatibilityProvider* StorageCompat = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	if (Storage && StorageCompat)
	{
		RowHandle ComponentRow = StorageCompat->FindRowWithCompatibleObjectExplicit(GetMeshComponent());
		
		if (const FVisibleInEditorColumn* VisibilityColumn = Storage->GetColumn<FVisibleInEditorColumn>(ComponentRow))
		{
			return !VisibilityColumn->bIsVisibleInEditor;
		}
	}
	return false; // default to always visible
}

#endif // WITH_EDITOR

FBoxSphereBounds UMeshEntityComponentImpl::GetLocalBounds() const
{
	// validate we don't call this while it's not initialized
	check(ProxyState > ProxyCreationState::Creating);
	return PrimitiveSceneDesc.LocalBounds;
}

bool UMeshEntityComponentImpl::IsFirstPersonRelevant() const
{
	return GetSceneProxyDesc().IsFirstPersonRelevant();
}

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
void UMeshEntityComponentImpl::OnPrecacheFinished(int32 JobSetThatJustCompleted)
{
	check(bGEnableMeshComponentPSOSupport);

	QUICK_SCOPE_CYCLE_COUNTER(STAT_PSOPrecacheFinishedTask);
	int32 CurrJobSetCompleted = LatestPSOPrecacheJobSetCompleted.load();
	while (CurrJobSetCompleted < JobSetThatJustCompleted && !LatestPSOPrecacheJobSetCompleted.compare_exchange_weak(CurrJobSetCompleted, JobSetThatJustCompleted)) {}
	MarkRenderStateDirty();
}

void UMeshEntityComponentImpl::RequestRecreateRenderStateWhenPSOPrecacheFinished(const FGraphEventArray& PSOPrecacheCompileEvents)
{
	check(bGEnableMeshComponentPSOSupport);

	struct FPSOPrecacheFinishedTask
	{
		explicit FPSOPrecacheFinishedTask(UMeshEntityComponentImpl* InImpl, int32 InJobSetThatJustCompleted)
			: WeakImpl(InImpl)
			, JobSetThatJustCompleted(InJobSetThatJustCompleted)
		{
		}

		static TStatId GetStatId() { return TStatId(); }
		static ENamedThreads::Type GetDesiredThread() { return ENamedThreads::GameThread; }
		static ESubsequentsMode::Type GetSubsequentsMode() { return ESubsequentsMode::TrackSubsequents; }

		void DoTask(ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
		{
			if (UMeshEntityComponentImpl* Impl = WeakImpl.Get())
			{
				// Validate that the component is still part of a streamed-in level
				if (Impl->GetWorld())
				{
					Impl->OnPrecacheFinished(JobSetThatJustCompleted);
				}
			}
		}

		TWeakObjectPtr<UMeshEntityComponentImpl> WeakImpl;
		int32 JobSetThatJustCompleted;
	};

	// If the proxy creation strategy relies on knowing when the precached PSO has been compiled,
	// schedule a task to mark the render state dirty when all PSOs are compiled so the proxy gets recreated.
	if (GetPSOPrecacheProxyCreationStrategy() != EPSOPrecacheProxyCreationStrategy::AlwaysCreate)
	{
		LatestPSOPrecacheJobSet++;
		// Even if PSOPrecacheCompileEvents is empty, still push the completion task as it needs to run on the Game Thread and call MarkRenderStateDirty
		TGraphTask<FPSOPrecacheFinishedTask>::CreateTask(&PSOPrecacheCompileEvents).ConstructAndDispatchWhenReady(this, LatestPSOPrecacheJobSet);
	}
	bPSOPrecacheCalled = true;
}

void UMeshEntityComponentImpl::SetupPrecachePSOParams(FPSOPrecacheParams& Params)
{
	check(bGEnableMeshComponentPSOSupport);

	const FPrimitiveSceneProxyDesc& SceneProxyDesc = GetSceneProxyDesc();

	// Default fields
	Params.bRenderInMainPass = SceneProxyDesc.bRenderInMainPass;
	Params.bRenderInDepthPass = SceneProxyDesc.bRenderInDepthPass;
	Params.bRenderCustomDepth = SceneProxyDesc.bRenderInDepthPass;
	Params.bUsesIndirectLightingCache = SceneProxyDesc.bHasStaticLighting && SceneProxyDesc.IndirectLightingCacheQuality != ILCQ_Off;
	Params.bStaticLighting = SceneProxyDesc.bHasStaticLighting;
	Params.SetStencilWriteMask(FRendererStencilMaskEvaluation::ToStencilMask(SceneProxyDesc.CustomDepthStencilWriteMask));
	Params.SetMobility(SceneProxyDesc.Mobility);

	// Dynamic fields
	verse::mesh_component* MeshComponent = GetMeshComponent();

	Params.bCastShadowAsTwoSided = MeshComponent->GetCastShadowAsTwoSided();
	Params.bCastShadow = MeshComponent->GetCastShadow();
	Params.bAffectDynamicIndirectLighting = MeshComponent->GetAffectDynamicIndirectLighting();

	TArray<UMaterialInterface*> UsedMaterials;
	GetUsedMaterials(UsedMaterials);

	for (const UMaterialInterface* MaterialInterface : UsedMaterials)
	{
		if (MaterialInterface && MaterialInterface->IsUsingWorldPositionOffset_Concurrent(GMaxRHIShaderPlatform))
		{
			Params.bAnyMaterialHasWorldPositionOffset = true;
			break;
		}
	}
}

#endif

bool UMeshEntityComponentImpl::IsPSOPrecaching() const
{
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	return bGEnableMeshComponentPSOSupport && (LatestPSOPrecacheJobSetCompleted != LatestPSOPrecacheJobSet);
#else
	return false;
#endif
}

bool UMeshEntityComponentImpl::UsePSOPrecacheFallbackMaterial() const
{
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	return bGEnableMeshComponentPSOSupport && IsPSOPrecaching() && GetPSOPrecacheProxyCreationStrategy() == EPSOPrecacheProxyCreationStrategy::UseFallbackMaterialUntilPSOPrecached;
#else
	return false;
#endif
}

bool UMeshEntityComponentImpl::CheckPSOPrecachingAndBoostPriority(EPSOPrecachePriority NewPSOPrecachePriority)
{
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	check(bGEnableMeshComponentPSOSupport);

	bool bPrecacheStillRunning = IsPSOPrecaching();

	ensure(!IsComponentPSOPrecachingEnabled() || bPSOPrecacheCalled);
	check(NewPSOPrecachePriority == EPSOPrecachePriority::High || NewPSOPrecachePriority == EPSOPrecachePriority::Highest);

	if (bPrecacheStillRunning && PSOPrecacheRequestPriority < NewPSOPrecachePriority)
	{
		// Only boost PSO priority if PSO task was started
		if (LatestPSOPrecacheJobSetCompleted != LatestPSOPrecacheJobSet)
		{
			BoostPSOPriority(NewPSOPrecachePriority, MaterialPSOPrecacheRequestIDs);
		}
		PSOPrecacheRequestPriority = NewPSOPrecachePriority;
	}
	return bPrecacheStillRunning;
#else
	return false;
#endif
}

bool UMeshEntityComponentImpl::IsRenderStateCreated() const 
{
	return ProxyState == ProxyCreationState::Created;
}

bool UMeshEntityComponentImpl::IsRenderStateDirty() const 
{
	return bRenderStateDirty;
}

bool UMeshEntityComponentImpl::IsRegistered() const 
{
	//@ec-todo: Should be synced with AddedToWorld, but not available yet as an API
	return (ProxyState != ProxyCreationState::None);
}

bool UMeshEntityComponentImpl::IsUnreachable() const
{
	return Super::IsUnreachable();
}

bool UMeshEntityComponentImpl::IsStaticMobility() const
{
	return false;
}

bool UMeshEntityComponentImpl::IsMipStreamingForced() const
{
	return false;
}

UWorld* UMeshEntityComponentImpl::GetWorld() const
{
	return Super::GetWorld();
}

FSceneInterface* UMeshEntityComponentImpl::GetScene() const 
{
	if (UWorld* World = GetWorld())
	{
		return World->Scene;
	}
	return nullptr;
}

FPrimitiveSceneProxy* UMeshEntityComponentImpl::GetSceneProxy() const 
{
	return PrimitiveSceneData.SceneProxy;
}

void UMeshEntityComponentImpl::GetPrimitiveStats(FPrimitiveStats& PrimitiveStats) const
{
	//@todo-ec: implement
}

UObject* UMeshEntityComponentImpl::GetUObject()
{
	return this;
}

const UObject* UMeshEntityComponentImpl::GetUObject() const
{
	return this;
}

void UMeshEntityComponentImpl::MarkRenderStateDirty() 
{
	bRenderStateDirty = true;
	SignalRenderProxyUpdate();
}

void UMeshEntityComponentImpl::OnRenderAssetFirstLodChange(const UStreamableRenderAsset* RenderAsset, int32 FirstLodIndex)
{
	// Implementation not required.
}

void UMeshEntityComponentImpl::DestroyRenderState()
{
	if (ProxyState == ProxyCreationState::Created)
	{
		GetWorldChecked()->Scene->RemovePrimitive(&PrimitiveSceneDesc);

		bRenderStateDirty = false;
		bRenderTransformDirty = false;

#if WITH_EDITOR
		FObjectCacheEventSink::NotifyRenderStateChanged_Concurrent(this);
#endif

		ProxyState = ProxyCreationState::Pending;
	}
}

void UMeshEntityComponentImpl::CreateRenderState(FRegisterComponentContext* Context) 
{
	//@todo-ec: Batch registration support
	/*if (Context)
	{
	}*/
	check(ProxyState == ProxyCreationState::Pending);
	check(!PrimitiveSceneData.SceneProxy);

	bRenderStateDirty = false;
	bRenderTransformDirty = false;

#if WITH_EDITOR
	FObjectCacheEventSink::NotifyRenderStateChanged_Concurrent(this);
#endif

	FSceneInterface* Scene = GetScene();
	check(Scene);

	BuildSceneDesc();
	Scene->AddPrimitive(&PrimitiveSceneDesc);

	ProxyState = ProxyCreationState::Created;

	ConditionalNotifyStreamingPrimitiveUpdated_Concurrent();
}

FString UMeshEntityComponentImpl::GetName() const
{
	return Super::GetName();
}

FString UMeshEntityComponentImpl::GetFullName() const
{
	return Super::GetFullName();
}

void UMeshEntityComponentImpl::PrecachePSOs() 
{
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	if (bGEnableMeshComponentPSOSupport)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UMeshEntityComponentImpl::PrecachePSOs);

		// Clear the current request data
		MaterialPSOPrecacheRequestIDs.Empty();

		// Collect the data from the derived classes
		FPSOPrecacheParams PSOPrecacheParams;
		SetupPrecachePSOParams(PSOPrecacheParams);

		FMaterialInterfacePSOPrecacheParamsList PSOPrecacheDataArray;
		CollectPSOPrecacheData(PSOPrecacheParams, PSOPrecacheDataArray);

		// Set priority
		for (FMaterialInterfacePSOPrecacheParams& Params : PSOPrecacheDataArray)
		{
			Params.Priority = PSOPrecacheRequestPriority;
		}

		FGraphEventArray GraphEvents;
		PrecacheMaterialPSOs(PSOPrecacheDataArray, MaterialPSOPrecacheRequestIDs, GraphEvents);

		RequestRecreateRenderStateWhenPSOPrecacheFinished(GraphEvents);
	}
#endif
}

FTransform UMeshEntityComponentImpl::GetTransform() const 
{
	verse::mesh_component* MeshComponent = GetMeshComponent();
	check(MeshComponent);

	return MeshComponent->GetTransform();
}

const FBoxSphereBounds& UMeshEntityComponentImpl::GetBounds() const
{
	// validate we don't call this while it's not initialized
	check(ProxyState != ProxyCreationState::None);
	return PrimitiveSceneDesc.Bounds;
}

float UMeshEntityComponentImpl::GetLastRenderTimeOnScreen() const 
{
	return PrimitiveSceneData.GetLastRenderTimeOnScreen();
}

UObject* UMeshEntityComponentImpl::GetOwner() const 
{
	return GetEntity();
}

FRenderAssetOwnerStreamingState& UMeshEntityComponentImpl::GetStreamingState() const
{
	return StreamingState;
}

ULevel* UMeshEntityComponentImpl::GetComponentLevel() const
{
	verse::entity* VerseEntity = GetEntity();
	return VerseEntity ? VerseEntity->GetLevel() : nullptr;
}

IPrimitiveComponent* UMeshEntityComponentImpl::GetLODParentPrimitive() const
{
	// No nested primitives
	return nullptr;
}

float UMeshEntityComponentImpl::GetMinDrawDistance() const
{
	return GetSceneProxyDesc().MinDrawDistance;
}

float UMeshEntityComponentImpl::GetStreamingScale() const
{
	return 1.0f;
}

UStreamableRenderAsset* UMeshEntityComponentImpl::GetStreamableNaniteAsset() const
{
	return nullptr;
}

void UMeshEntityComponentImpl::GetStreamingRenderAssetInfo(FStreamingTextureLevelContext& LevelContext, TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingRenderAssets) const
{
}

FString UMeshEntityComponentImpl::GetOwnerName() const 
{
	verse::entity* Entity = GetEntity();
	return Entity ? Entity->GetName() : FString();
}

#if WITH_EDITOR
HHitProxy* UMeshEntityComponentImpl::CreateMeshHitProxy(int32 SectionIndex, int32 MaterialIndex) 
{
	return new HEntityComponentHitProxy(GetMeshComponent(), SectionIndex, MaterialIndex);
}
#endif

HHitProxy* UMeshEntityComponentImpl::CreatePrimitiveHitProxies(TArray<TRefCountPtr<HHitProxy> >& OutHitProxies) 
{
	HHitProxy* MeshHitProxy = new HEntityComponentHitProxy(GetMeshComponent());
	OutHitProxies.Add(MeshHitProxy);
	return MeshHitProxy;
}

void UMeshEntityComponentImpl::ConditionalNotifyStreamingPrimitiveUpdated_Concurrent() const
{
	if (!StreamingState.IsIgnoreStreamingManagerUpdate())
	{
		if (FStreamingManagerCollection* Collection = IStreamingManager::Get_Concurrent())
		{
			Collection->NotifyPrimitiveUpdated_Concurrent(this);
		}
	}
}
