// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FastGeoDecalComponent.h"
#include "FastGeoContainer.h"
#include "FastGeoWorldSubsystem.h"
#include "FastGeoRegisteredComponent.h"
#include "FastGeoDestroyRenderStateContext.h"
#include "FastGeoPSOWeakPtrTraits.h"
#include "Components/DecalComponent.h"
#include "Decals/DecalBatching.h"
#include "FastGeoComponentCluster.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Engine/World.h"
#include "PSOPrecacheParams.h"
#include "TimerManager.h"
#include "Decals/DecalLifespan.h"
#include "SceneInterface.h"
#include "SceneProxies/DecalSceneProxy.h"
#include "Streaming/RenderAssetOwnerStreamingState.h"

#if WITH_EDITOR
#include "ObjectCacheEventSink.h"
#endif

namespace FastGeo::Private::Decal
{
	static int32 GBatching = 1;
	static FAutoConsoleVariableRef CVarBatching(
		TEXT("FastGeo.Decal.Batching"),
		GBatching,
		TEXT("Merge FastGeo decals of one cell sharing material, sort order and visibility flags into one decal primitive with one instance per decal (1, default), or keep one primitive per decal (0). Read when a cell is built."),
		ECVF_Default);
}

const FFastGeoElementType FFastGeoDecalComponent::Type(&FFastGeoComponent::Type);

FFastGeoDecalComponent::FFastGeoDecalComponent(int32 InComponentIndex, FFastGeoElementType InType)
	: Super(InComponentIndex, InType)
	, DecalSize(FVector::ZeroVector)
	, bIsVisible(true)
	, DecalPrimitive(nullptr)
{
}

FFastGeoDecalComponent::FFastGeoDecalComponent(const FFastGeoDecalComponent& Other)
	: Super(Other)
	, DecalSize(Other.DecalSize)
	, DecalDesc(Other.DecalDesc)
	, bIsVisible(Other.bIsVisible)
	, bDestroyOwnerAfterFade(Other.bDestroyOwnerAfterFade)
	, BatchedDecals(Other.BatchedDecals)
	, bFadeCompleted(false)
	, DecalPrimitive(nullptr)
{
}

#if WITH_EDITOR
void FFastGeoDecalComponent::InitializeFromComponent(UActorComponent* Component)
{
	Super::InitializeFromComponent(Component);

	UDecalComponent* DecalComponent = CastChecked<UDecalComponent>(Component);
	DecalDesc = FDecalDesc(DecalComponent);
	DecalSize = DecalComponent->DecalSize;
	bIsVisible = DecalDesc.bDrawInGame;
	bDestroyOwnerAfterFade = DecalComponent->bDestroyOwnerAfterFade;
	check(DecalDesc.Bounds == CalcBounds());
}

bool FFastGeoDecalComponent::TryMerge(FFastGeoDecalComponent const& InOther)
{
	if (FastGeo::Private::Decal::GBatching == 0 || !CanBatch() || !InOther.CanBatch())
	{
		return false;
	}

	// The primitive draws by the detail mode of its component, so decals of different detail modes stay apart.
	const UE::Decal::Batching::FBatchKey Key = UE::Decal::Batching::MakeBatchKey(DecalDesc, uint64(DetailMode.GetValue()));
	const UE::Decal::Batching::FBatchKey OtherKey = UE::Decal::Batching::MakeBatchKey(InOther.DecalDesc, uint64(InOther.DetailMode.GetValue()));
	if (Key != OtherKey)
	{
		return false;
	}

	BatchedDecals.Add(InOther.MakeBatchedDecal());
	BatchedDecals.Append(InOther.BatchedDecals);
	DecalDesc.Bounds = CalcBounds();
	return true;
}
#endif

FFastGeoDecalComponent::FBatchedDecal FFastGeoDecalComponent::MakeBatchedDecal() const
{
	FBatchedDecal Decal;
	Decal.LocalTransform = LocalTransform;
	Decal.LocalTransform.SetScale3D(LocalTransform.GetScale3D() * DecalSize);
	Decal.WorldTransform = GetTransformIncludingDecalSize();
	Decal.Color = DecalDesc.DecalColor;
	Decal.FadeScreenSize = DecalDesc.FadeScreenSize;
	Decal.FadeDuration = DecalDesc.FadeDuration;
	Decal.FadeStartDelay = DecalDesc.FadeStartDelay;
	Decal.FadeInDuration = DecalDesc.FadeInDuration;
	Decal.FadeInStartDelay = DecalDesc.FadeInStartDelay;
	return Decal;
}

void FFastGeoDecalComponent::ForEachMaterial(TFunctionRef<void(UMaterialInterface*, bool bIsNaniteOverride)> Func) const
{
	if (DecalDesc.DecalMaterial)
	{
		Func(DecalDesc.DecalMaterial, false);
	}
}

void FFastGeoDecalComponent::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	Ar << DecalSize;
	FArchive_Serialize_BitfieldBool(Ar, bIsVisible);
	FArchive_Serialize_BitfieldBool(Ar, bDestroyOwnerAfterFade);
	Ar << BatchedDecals;

	// Serialize persistent data from FDecalDesc
	Ar << DecalDesc.DecalMaterial;
	Ar << DecalDesc.TransformWithDecalScale;
	Ar << DecalDesc.Bounds;
	Ar << DecalDesc.DecalColor;
	Ar << DecalDesc.InitializationWorldTimeSeconds;
	Ar << DecalDesc.FadeScreenSize;
	Ar << DecalDesc.FadeDuration;
	Ar << DecalDesc.FadeStartDelay;
	Ar << DecalDesc.FadeInDuration;
	Ar << DecalDesc.FadeInStartDelay;
	Ar << DecalDesc.SortOrder;
	FArchive_Serialize_BitfieldBool(Ar, DecalDesc.bDrawInGame);
	FArchive_Serialize_BitfieldBool(Ar, DecalDesc.bDrawInEditor);
	FArchive_Serialize_BitfieldBool(Ar, DecalDesc.bShouldFade);
}

void FFastGeoDecalComponent::ApplyWorldTransform(const FTransform& InTransform)
{
	Super::ApplyWorldTransform(InTransform);

	for (FBatchedDecal& Decal : BatchedDecals)
	{
		Decal.WorldTransform = Decal.LocalTransform * InTransform;
	}
	DecalDesc.Bounds = CalcBounds();
	DecalDesc.TransformWithDecalScale = GetTransformIncludingDecalSize();
}

void FFastGeoDecalComponent::UpdateVisibility()
{
	{
		// Render state creation writes the neighbouring desc bitfields under this lock, possibly on a worker thread.
		FWriteScopeLock WriteLock(*Lock.Get());
		UpdateVisibilityInternal();
	}

	Super::MarkRenderStateDirty(true);
}

void FFastGeoDecalComponent::UpdateVisibilityInternal()
{
	DecalDesc.bDrawInGame = bIsVisible && GetOwnerComponentCluster()->IsVisible();
#if !UE_BUILD_SHIPPING
	DecalDesc.bDrawInGame = DecalDesc.bDrawInGame && UFastGeoWorldSubsystem::IsFastGeoVisible();
#endif
}

bool FFastGeoDecalComponent::ShouldComponentAddToRenderScene() const
{
	return Super::ShouldComponentAddToRenderScene() && DecalDesc.bDrawInGame && !bFadeCompleted;
}

void FFastGeoDecalComponent::CreateRenderState(FRegisterComponentContext* Context)
{
	if (!ShouldComponentAddToRenderScene())
	{
		ProxyState = EProxyCreationState::None;
		// Otherwise a decal recreated while hidden stays dirty, and the visibility update that shows it is dropped.
		bRenderStateDirty = false;
		return;
	}

	FWriteScopeLock WriteLock(*Lock.Get());
	check(ProxyState == EProxyCreationState::None || ProxyState == EProxyCreationState::Delayed);
	check(!DecalPrimitive);
	ProxyState = EProxyCreationState::Creating;
	bRenderStateDirty = false;

#if WITH_EDITOR
	NotifyRenderStateChanged();
#endif

	ESceneProxyCreationError Error;
	DecalPrimitive = CreateDecalPrimitive(Error);
	if (DecalPrimitive)
	{
		ProxyState = EProxyCreationState::Created;

		// Merged decals have no lifespan (CanBatch), only single-instance decals run the lifespan timer.
		const float LifeSpan = UE::Decal::Lifespan::Get(DecalDesc.FadeStartDelay, DecalDesc.FadeDuration);
		if (LifeSpan > 0 && !DecalPrimitive->IsBatched())
		{
			AsyncTask(ENamedThreads::GameThread, [Component = FFastGeoRegisteredComponent(this), LifeSpan]()
			{
				if (FFastGeoDecalComponent* DecalComponent = Component.TryGetRegistered<FFastGeoDecalComponent>())
				{
					DecalComponent->SetLifeSpan(LifeSpan);
				}
			});
		}
	}
	else if (Error == ESceneProxyCreationError::WaitingPSOs)
	{
		ProxyState = EProxyCreationState::Delayed;
	}
	else
	{
		ProxyState = EProxyCreationState::None;
	}
}

FDecalPrimitive* FFastGeoDecalComponent::CreateDecalPrimitive(ESceneProxyCreationError& OutError)
{
	check(!DecalPrimitive);

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	// Skip PSO delay during blocking wait -- GT cannot pump tasks so PSO callbacks won't fire.
	const bool bForceCreate = GetOwnerContainer()->GetWorldSubsystem()->IsWaitingForCompletion();
	if (PSOPrecacheComponentData.IsPSOPrecaching() && GetPSOPrecacheProxyCreationStrategy() != EPSOPrecacheProxyCreationStrategy::AlwaysCreate && !bForceCreate)
	{
		OutError = ESceneProxyCreationError::WaitingPSOs;
		return nullptr;
	}
#endif

	OutError = ESceneProxyCreationError::None;
	InitializeSceneProxyDescDynamicProperties();

	FSceneInterface* Scene = GetScene();
	check(Scene);

	FDecalPrimitive::FOwnerInfo OwnerInfo;
	OwnerInfo.Owner = GetOwnerContainer();
#if WITH_EDITOR
	OwnerInfo.PrimitiveComponentInterface = this;
#endif
#if STATS
	OwnerInfo.StatId = DecalDesc.DecalMaterial ? DecalDesc.DecalMaterial->GetStatID(true) : TStatId();
#endif

	if (LifetimeFadeSpawnTime < 0.0f)
	{
		LifetimeFadeSpawnTime = GetWorldTimeSeconds();
	}
	const float SpawnTime = LifetimeFadeSpawnTime;
	if (BatchedDecals.IsEmpty())
	{
		return FDecalPrimitive::CreateSingle(*Scene, DecalDesc, SpawnTime, OwnerInfo);
	}

	// One instance per decal, the decal of the component itself first. The decals share material, sort order and
	// visibility flags (TryMerge).
	const FVector PrimitiveOrigin = WorldTransform.GetLocation();
	const bool bShouldFade = DecalDesc.bShouldFade;
	TArray<FDecalInstance> Instances;
	Instances.Reserve(1 + BatchedDecals.Num());
	auto AddInstance = [&Instances, &PrimitiveOrigin, SpawnTime, bShouldFade](FBatchedDecal const& InDecal)
	{
		FDecalInstance& Instance = Instances.AddDefaulted_GetRef();
		FTransform DecalToPrimitive = InDecal.WorldTransform;
		DecalToPrimitive.SetLocation(DecalToPrimitive.GetLocation() - PrimitiveOrigin);
		Instance.LocalToPrimitive = FDecalInstance::MakeLocalToPrimitive(DecalToPrimitive, FVector::OneVector);
		Instance.Color = InDecal.Color;
		Instance.FadeScreenSize = InDecal.FadeScreenSize;
		if (bShouldFade)
		{
			Instance.LifetimeFade = FDecalLifetimeFade::Make(SpawnTime, InDecal.FadeDuration, InDecal.FadeStartDelay, InDecal.FadeInDuration, InDecal.FadeInStartDelay);
		}
	};
	AddInstance(MakeBatchedDecal());
	for (FBatchedDecal const& Decal : BatchedDecals)
	{
		AddInstance(Decal);
	}
	return FDecalPrimitive::CreateBatched(*Scene, DecalDesc, PrimitiveOrigin, MoveTemp(Instances), OwnerInfo);
}

bool FFastGeoDecalComponent::CanBatch() const
{
	// Lifespan decals are addressed individually: their timer removes the render state once the fade completes.
	// bDestroyOwnerAfterFade (on by default) only matters with an actual fade out, as for the lifespan rule.
	const bool bHasLifespan = UE::Decal::Lifespan::Get(DecalDesc.FadeStartDelay, DecalDesc.FadeDuration) > 0.0f;
	const bool bDestroysOwner = UE::Decal::Lifespan::ShouldDestroyOwnerAfterFade(bDestroyOwnerAfterFade, DecalDesc.FadeStartDelay, DecalDesc.FadeDuration);
	return UE::Decal::Batching::CanBatch(DecalDesc, bHasLifespan || bDestroysOwner);
}

void FFastGeoDecalComponent::InitializeSceneProxyDescDynamicProperties()
{
	UpdateVisibilityInternal();
	// The serialized value comes from the editor build of the cell (FDecalDesc fades only outside the
	// editor and in PIE), so it is always false. The lifetime fade is decided by the world the decal renders in.
	DecalDesc.bShouldFade = ShouldFadeInWorld(GetWorld());
}

bool FFastGeoDecalComponent::ShouldFadeInWorld(const UWorld* InWorld)
{
	return InWorld && InWorld->IsGameWorld();
}

void FFastGeoDecalComponent::DestroyRenderState(FFastGeoDestroyRenderStateContext* Context)
{
	FWriteScopeLock WriteLock(*Lock.Get());
	if (DecalPrimitive)
	{
		FSceneInterface* Scene = GetScene();
		check(Scene);
		check(ProxyState == EProxyCreationState::Created);

		FFastGeoDestroyRenderStateContext::DestroyProxy(Context, DecalPrimitive, Scene);

		DecalPrimitive = nullptr;
		ProxyState = EProxyCreationState::None;
		bRenderStateDirty = false;

#if WITH_EDITOR
		NotifyRenderStateChanged();
#endif
	}
	else
	{
		check(ProxyState == EProxyCreationState::None || ProxyState == EProxyCreationState::Delayed);
		ProxyState = EProxyCreationState::None;
	}
}

FBoxSphereBounds FFastGeoDecalComponent::CalcBounds() const
{
	FBoxSphereBounds Bounds = FBoxSphereBounds(FVector(0, 0, 0), DecalSize, DecalSize.Size()).TransformBy(WorldTransform);
	for (FBatchedDecal const& Decal : BatchedDecals)
	{
		Bounds = Bounds + FBoxSphereBounds(FVector::ZeroVector, FVector::OneVector, FVector::OneVector.Size()).TransformBy(Decal.WorldTransform);
	}
	return Bounds;
}

FTransform FFastGeoDecalComponent::GetTransformIncludingDecalSize() const
{
	FTransform Ret = WorldTransform;
	Ret.SetScale3D(Ret.GetScale3D() * DecalSize);
	return Ret;
}

#if WITH_EDITOR
void FFastGeoDecalComponent::NotifyRenderStateChanged()
{
	FObjectCacheEventSink::NotifyRenderStateChanged_Concurrent(this);
}
#endif

bool FFastGeoDecalComponent::IsRenderStateCreated() const
{
	return Super::IsRenderStateCreated();
}

bool FFastGeoDecalComponent::IsRenderStateDirty() const
{
	return Super::IsRenderStateDirty();
}

bool FFastGeoDecalComponent::ShouldCreateRenderState() const
{
	return ShouldComponentAddToRenderScene();
}

bool FFastGeoDecalComponent::IsRegistered() const
{
	if (UFastGeoContainer* Container = GetOwnerContainer(); ensure(Container))
	{
		return Container->IsRegistered() || Container->IsRegistering();
	}
	return false;
}

bool FFastGeoDecalComponent::IsUnreachable() const
{
	const UObject* OwnerPtr = GetOwnerContainer();
	return !OwnerPtr || OwnerPtr->IsUnreachable();
}

UWorld* FFastGeoDecalComponent::GetWorld() const
{
	return Super::GetWorld();
}

FSceneInterface* FFastGeoDecalComponent::GetScene() const
{
	return Super::GetScene();
}

void FFastGeoDecalComponent::GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials) const
{
	// The assigned material, as UDecalComponent reports it (not the default decal material the primitive may fall back to).
	if (DecalDesc.DecalMaterial)
	{
		OutMaterials.Add(DecalDesc.DecalMaterial);
	}
}

void FFastGeoDecalComponent::MarkRenderStateDirty()
{
	Super::MarkRenderStateDirty(false);
}

void FFastGeoDecalComponent::DestroyRenderState()
{
	DestroyRenderState(nullptr);
}

FString FFastGeoDecalComponent::GetName() const
{
	return GetNameSafe(GetOwnerContainer());
}

FString FFastGeoDecalComponent::GetFullName() const
{
	return GetFullNameSafe(GetOwnerContainer());
}

FTransform FFastGeoDecalComponent::GetTransform() const
{
	return WorldTransform;
}

const FBoxSphereBounds& FFastGeoDecalComponent::GetBounds() const
{
	return DecalDesc.Bounds;
}

UObject* FFastGeoDecalComponent::GetUObject()
{
	return GetOwnerContainer();
}

const UObject* FFastGeoDecalComponent::GetUObject() const
{
	return GetOwnerContainer();
}

void FFastGeoDecalComponent::PrecachePSOs()
{
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	PrecachePSOs_Concurrent();
#endif
}

UObject* FFastGeoDecalComponent::GetOwner() const
{
	return GetOwnerContainer();
}

FString FFastGeoDecalComponent::GetOwnerName() const
{
	return GetNameSafe(GetOwnerContainer());
}

// The functions below serve the texture streamer, which FastGeo does not use (as FFastGeoPrimitiveComponent).
static FRenderAssetOwnerStreamingState GFastGeoDecalStreamingStateStub;
FRenderAssetOwnerStreamingState& FFastGeoDecalComponent::GetStreamingState() const
{
	return GFastGeoDecalStreamingStateStub;
}

void FFastGeoDecalComponent::SetLifeSpan(const float InLifeSpan)
{
	check(IsInGameThread());
	UWorld* World = GetWorld();
	// The decal lives until its fade ends, the spawn time of its first render state plus the lifespan. Each render
	// state restarts the timer towards that time, measured in live world time (this runs a queue hop later), which also
	// binds the current registration (the callback of a timer from an earlier one does nothing). The render state that
	// queued this call has set LifetimeFadeSpawnTime, and nothing changes it afterwards. Editor worlds do not fade.
	check(LifetimeFadeSpawnTime >= 0.0f);
	const float RemainingLifeSpan = LifetimeFadeSpawnTime + InLifeSpan - World->GetTimeSeconds();
	if (RemainingLifeSpan <= 0.0f && ShouldFadeInWorld(World))
	{
		UE::Decal::Lifespan::SetTimer(*World, TimerHandle_DestroyDecalComponent, 0.0f, FTimerDelegate());
		OnLifeSpanExpired();
		return;
	}

	FFastGeoRegisteredComponent Component(this);
	UE::Decal::Lifespan::SetTimer(*World, TimerHandle_DestroyDecalComponent, RemainingLifeSpan, FTimerDelegate::CreateLambda([Component]()
	{
		if (FFastGeoDecalComponent* DecalComponent = Component.TryGetRegistered<FFastGeoDecalComponent>())
		{
			DecalComponent->OnLifeSpanExpired();
		}
	}));
}

void FFastGeoDecalComponent::OnLifeSpanExpired()
{
	if (bDestroyOwnerAfterFade)
	{
		bFadeCompleted = true;
	}
	DestroyRenderState(nullptr);
}

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
bool FFastGeoDecalComponent::ShouldPrecachePSOs() const
{
	return Super::ShouldPrecachePSOs() && DecalDesc.DecalMaterial && !DecalDesc.DecalMaterial->HasAnyFlags(RF_NeedPostLoad);
}

void FFastGeoDecalComponent::PrecachePSOs_Concurrent()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FFastGeoDecalComponent::PrecachePSOs_Concurrent);
	if (!ShouldPrecachePSOs())
	{
		return;
	}

	FPSOPrecacheParams PSOPrecacheParams;
	FPSOPrecacheVertexFactoryDataList VertexFactoryDataList;
	VertexFactoryDataList.Add(FDecalSceneProxy::GetBoxPSOPrecacheVertexFactoryData());

	// Immediately create at high priority and thus doesn't need boosting anymore
	TArray<FMaterialPSOPrecacheRequestID> MaterialPSOPrecacheRequestIDs;
	FGraphEventArray PSOPrecacheCompileEvents = DecalDesc.DecalMaterial->PrecachePSOs(VertexFactoryDataList, PSOPrecacheParams, EPSOPrecachePriority::High, MaterialPSOPrecacheRequestIDs);

	auto OnPrecacheFinishedGT = [WeakComponent = FWeakFastGeoComponent(this)]()
	{
		if (FFastGeoDecalComponent* Component = WeakComponent.Get<FFastGeoDecalComponent>())
		{
			if (UFastGeoContainer* Container = Component->GetOwnerContainer())
			{
				if (Container->GetWorld())
				{
					Container->OnComponentPSOPrecacheCompleted(Component);
				}
			}
		}
	};

	PSOPrecacheComponentData.SetMaterialPSOPrecacheData(this, MaterialPSOPrecacheRequestIDs, PSOPrecacheCompileEvents, OnPrecacheFinishedGT);
}
#endif
