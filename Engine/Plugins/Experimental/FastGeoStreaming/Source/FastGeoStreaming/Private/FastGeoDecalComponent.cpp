// Copyright Epic Games, Inc. All Rights Reserved.

#include "FastGeoDecalComponent.h"
#include "FastGeoContainer.h"
#include "FastGeoWorldSubsystem.h"
#include "FastGeoRegisteredComponent.h"
#include "FastGeoDestroyRenderStateContext.h"
#include "FastGeoPSOPrecacheFinishedTask.h"
#include "Components/DecalComponent.h"
#include "SceneProxies/DeferredDecalProxy.h"
#include "Materials/MaterialInterface.h"
#include "Engine/World.h"
#include "TimerManager.h"
#include "SceneInterface.h"

const FFastGeoElementType FFastGeoDecalComponent::Type(&FFastGeoComponent::Type);

FFastGeoDecalComponent::FFastGeoDecalComponent(int32 InComponentIndex, FFastGeoElementType InType)
	: Super(InComponentIndex, InType)
	, DecalSize(FVector::ZeroVector)
	, bIsVisible(true)
	, SceneProxy(nullptr)
	, Lock(MakeUnique<FRWLock>())
{
}

FFastGeoDecalComponent::FFastGeoDecalComponent(const FFastGeoDecalComponent& Other)
	: Super(Other)
	, LocalTransform(Other.LocalTransform)
	, WorldTransform(Other.WorldTransform)
	, DecalSize(Other.DecalSize)
	, bIsVisible(Other.bIsVisible)
	, SceneProxyDesc(Other.SceneProxyDesc)
	, SceneProxy(nullptr)
	, Lock(MakeUnique<FRWLock>())
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	, LatestPSOPrecacheJobSetCompleted(0)
	, LatestPSOPrecacheJobSet(0)
#endif
{
}

#if WITH_EDITOR
void FFastGeoDecalComponent::InitializeFromComponent(UActorComponent* Component)
{
	Super::InitializeFromComponent(Component);

	UDecalComponent* DecalComponent = CastChecked<UDecalComponent>(Component);
	DecalComponent->UpdateComponentToWorld();
	SceneProxyDesc = FDeferredDecalSceneProxyDesc(DecalComponent);
	LocalTransform = DecalComponent->GetComponentToWorld();
	WorldTransform = LocalTransform;
	DecalSize = DecalComponent->DecalSize;
	bIsVisible = SceneProxyDesc.bDrawInGame;
	check(SceneProxyDesc.Bounds == CalcBounds());
}
#endif

void FFastGeoDecalComponent::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	Ar << LocalTransform;
	Ar << WorldTransform;
	Ar << DecalSize;
	FArchive_Serialize_BitfieldBool(Ar, bIsVisible);

	// Serialize persistent data from FDeferredDecalSceneProxyDesc
	Ar << SceneProxyDesc.DecalMaterial;
	Ar << SceneProxyDesc.TransformWithDecalScale;
	Ar << SceneProxyDesc.Bounds;
	Ar << SceneProxyDesc.DecalColor;
	Ar << SceneProxyDesc.InitializationWorldTimeSeconds;
	Ar << SceneProxyDesc.FadeScreenSize;
	Ar << SceneProxyDesc.FadeDuration;
	Ar << SceneProxyDesc.FadeStartDelay;
	Ar << SceneProxyDesc.FadeInDuration;
	Ar << SceneProxyDesc.FadeInStartDelay;
	Ar << SceneProxyDesc.SortOrder;
	FArchive_Serialize_BitfieldBool(Ar, SceneProxyDesc.bDrawInGame);
	FArchive_Serialize_BitfieldBool(Ar, SceneProxyDesc.bDrawInEditor);
	FArchive_Serialize_BitfieldBool(Ar, SceneProxyDesc.bShouldFade);
}

void FFastGeoDecalComponent::ApplyWorldTransform(const FTransform& InTransform)
{
	check(!GetOwnerContainer()->IsRegistered());
	WorldTransform = LocalTransform * InTransform;
	SceneProxyDesc.Bounds = CalcBounds();
	SceneProxyDesc.TransformWithDecalScale = GetTransformIncludingDecalSize();
}

void FFastGeoDecalComponent::UpdateVisibility()
{
	UpdateVisibilityInternal();
	MarkRenderStateDirty();
}

void FFastGeoDecalComponent::UpdateVisibilityInternal()
{
	SceneProxyDesc.bDrawInGame = bIsVisible && GetOwnerComponentCluster()->IsVisible();
#if !UE_BUILD_SHIPPING
	SceneProxyDesc.bDrawInGame = SceneProxyDesc.bDrawInGame && UFastGeoWorldSubsystem::IsFastGeoVisible();
#endif
}

bool FFastGeoDecalComponent::ShouldCreateRenderState() const
{
	return FApp::CanEverRender() && SceneProxyDesc.bDrawInGame;
}

void FFastGeoDecalComponent::CreateRenderState(FRegisterComponentContext* Context)
{
	FWriteScopeLock WriteLock(*Lock.Get());
	check(ProxyState == EProxyCreationState::None);
	check(!SceneProxy);
	ProxyState = EProxyCreationState::Creating;
	bRenderStateDirty = false;

	FSceneInterface* Scene = GetScene();
	check(Scene);

	ESceneProxyCreationError Error;
	SceneProxy = CreateSceneProxy(Error);
	if (SceneProxy)
	{
		const float SpawnTime = GetWorld()->GetTimeSeconds();
		TArray<FDeferredDecalUpdateParams> DecalsToAdd;
		DecalsToAdd.Add(
		{
			.Transform = SceneProxy->ComponentTrans,
			.DecalProxy = SceneProxy,
			.Bounds = SceneProxy->GetBounds(),
			.AbsSpawnTime = SpawnTime,
			.FadeDuration = SceneProxyDesc.FadeDuration,
			.FadeStartDelay = SceneProxyDesc.FadeStartDelay,
			.FadeInDuration = SceneProxyDesc.FadeInDuration,
			.FadeInStartDelay = SceneProxyDesc.FadeInStartDelay,
			.FadeScreenSize = SceneProxyDesc.FadeScreenSize,
			.SortOrder = SceneProxyDesc.SortOrder,
			.DecalColor = SceneProxyDesc.DecalColor,
			.OperationType = FDeferredDecalUpdateParams::EOperationType::AddToSceneAndUpdate,
		});
		Scene->BatchUpdateDecals(MoveTemp(DecalsToAdd));

		ProxyState = EProxyCreationState::Created;

		const float LifeSpan = SceneProxyDesc.FadeStartDelay + SceneProxyDesc.FadeDuration;
		if (LifeSpan > 0)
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

FDeferredDecalProxy* FFastGeoDecalComponent::CreateSceneProxy(ESceneProxyCreationError& OutError)
{
	check(!SceneProxy);

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	if (LatestPSOPrecacheJobSetCompleted != LatestPSOPrecacheJobSet && GetPSOPrecacheProxyCreationStrategy() == EPSOPrecacheProxyCreationStrategy::DelayUntilPSOPrecached)
	{
		OutError = ESceneProxyCreationError::WaitingPSOs;
		return nullptr;
	}
#endif

	OutError = ESceneProxyCreationError::None;
	InitializeSceneProxyDescDynamicProperties();
	SceneProxy = new FDeferredDecalProxy(SceneProxyDesc);
	return SceneProxy;
}

void FFastGeoDecalComponent::InitializeSceneProxyDescDynamicProperties()
{
	UpdateVisibilityInternal();
}

void FFastGeoDecalComponent::DestroyRenderState(FFastGeoDestroyRenderStateContext* Context)
{
	FWriteScopeLock WriteLock(*Lock.Get());
	if (SceneProxy)
	{
		FSceneInterface* Scene = GetScene();
		check(Scene);
		check(ProxyState == EProxyCreationState::Created);

		FFastGeoDestroyRenderStateContext::DestroyProxy(Context, SceneProxy, Scene);
		
		SceneProxy = nullptr;
		ProxyState = EProxyCreationState::None;
		bRenderStateDirty = false;
	}
	else
	{
		check(ProxyState == EProxyCreationState::None || ProxyState == EProxyCreationState::Delayed);
		ProxyState = EProxyCreationState::None;
	}
}

FBoxSphereBounds FFastGeoDecalComponent::CalcBounds() const
{
	return FBoxSphereBounds(FVector(0, 0, 0), DecalSize, DecalSize.Size()).TransformBy(WorldTransform);
}

FTransform FFastGeoDecalComponent::GetTransformIncludingDecalSize() const
{
	FTransform Ret = WorldTransform;
	Ret.SetScale3D(Ret.GetScale3D() * DecalSize);
	return Ret;
}

void FFastGeoDecalComponent::SetLifeSpan(const float InLifeSpan)
{
	check(IsInGameThread());
	if (TimerHandle_DestroyDecalComponent.IsValid())
	{
		GetWorld()->GetTimerManager().ClearTimer(TimerHandle_DestroyDecalComponent);
	}
	if (InLifeSpan > 0.f)
	{
		FFastGeoRegisteredComponent Component(this);
		GetWorld()->GetTimerManager().SetTimer(TimerHandle_DestroyDecalComponent, FTimerDelegate::CreateLambda([Component]()
		{
			if (FFastGeoDecalComponent* DecalComponent = Component.TryGetRegistered<FFastGeoDecalComponent>())
			{
				DecalComponent->DestroyRenderState(nullptr);
			}
		}), InLifeSpan, false);
	}
}

void FFastGeoDecalComponent::PrecachePSOs()
{
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
	TRACE_CPUPROFILER_EVENT_SCOPE(FFastGeoPrimitiveComponent::PrecachePSOs);

	if (!FApp::CanEverRender() || !IsComponentPSOPrecachingEnabled())
	{
		return;
	}

	if (SceneProxyDesc.DecalMaterial && !SceneProxyDesc.DecalMaterial->HasAnyFlags(RF_NeedPostLoad))
	{
		FPSOPrecacheParams PSOPrecacheParams;
		FPSOPrecacheVertexFactoryDataList VertexFactoryDataList;
		VertexFactoryDataList.Add(FPSOPrecacheVertexFactoryData(&FLocalVertexFactory::StaticType));

		// Immediately create at high priority and thus doesn't need boosting anymore
		TArray<FMaterialPSOPrecacheRequestID> MaterialPSOPrecacheRequestIDs;
		FGraphEventArray GraphEvents = SceneProxyDesc.DecalMaterial->PrecachePSOs(VertexFactoryDataList, PSOPrecacheParams, EPSOPrecachePriority::High, MaterialPSOPrecacheRequestIDs);

		// Request recreate of the render state when the PSO compilation is ready (if we want to delay proxy creation)
		if (GetPSOPrecacheProxyCreationStrategy() != EPSOPrecacheProxyCreationStrategy::AlwaysCreate)
		{
			LatestPSOPrecacheJobSet++;
			if (GraphEvents.Num() > 0)
			{
				TGraphTask<FFastGeoPSOPrecacheFinishedTask>::CreateTask(&GraphEvents).ConstructAndDispatchWhenReady(this, LatestPSOPrecacheJobSet);
			}
			else
			{
				// No graph events to wait on, the job set can be considered complete.
				LatestPSOPrecacheJobSetCompleted = LatestPSOPrecacheJobSet;
			}
		}
	}
#endif
}

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
void FFastGeoDecalComponent::OnPrecacheFinished(int32 JobSetThatJustCompleted)
{
	QUICK_SCOPE_CYCLE_COUNTER(STAT_PSOPrecacheFinishedTask);
	int32 CurrJobSetCompleted = LatestPSOPrecacheJobSetCompleted.load();
	while (CurrJobSetCompleted < JobSetThatJustCompleted && !LatestPSOPrecacheJobSetCompleted.compare_exchange_weak(CurrJobSetCompleted, JobSetThatJustCompleted)) {}
	MarkRenderStateDirty();
}
#endif