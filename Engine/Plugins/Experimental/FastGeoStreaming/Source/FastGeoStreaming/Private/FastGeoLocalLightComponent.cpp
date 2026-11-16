// Copyright Epic Games, Inc. All Rights Reserved.

#include "FastGeoLocalLightComponent.h"
#include "FastGeoContainer.h"
#include "FastGeoWorldSubsystem.h"
#include "FastGeoPSOWeakPtrTraits.h"
#include "Components/LocalLightComponent.h"
#include "PointLightSceneProxy.h"
#include "PointLightSceneProxyDesc.h"
#include "LightComponentId.h"
#include "RenderUtils.h"
#include "SceneInterface.h"
#include "StateStream/StateStreamLightUtils.h"
#include "StateStream/StateStreamTypes.h"
#include "StateStreamTypeId.h"

const FFastGeoElementType FFastGeoLocalLightComponent::Type(&FFastGeoComponent::Type);

FFastGeoLocalLightComponent::FFastGeoLocalLightComponent(int32 InComponentIndex, FFastGeoElementType InType)
	: Super(InComponentIndex, InType)
	, bAffectsWorld(true)
	, bSourceComponentIsVisible(true)
	, bIsVisible(true)
	, SceneProxy(nullptr)
{
}

FFastGeoLocalLightComponent::FFastGeoLocalLightComponent(const FFastGeoLocalLightComponent& Other)
	: Super(Other)
	, bAffectsWorld(Other.bAffectsWorld)
	, bSourceComponentIsVisible(Other.bSourceComponentIsVisible)
	, bIsVisible(true)
	, SceneProxy(nullptr)
{
}

FFastGeoLocalLightComponent::~FFastGeoLocalLightComponent()
{
	// Built by an async render state job and never published (its container went away before the job completed): nothing else owns it.
	delete PendingSceneProxy;
}

#if WITH_EDITOR
void FFastGeoLocalLightComponent::InitializeFromComponent(UActorComponent* Component)
{
	Super::InitializeFromComponent(Component);

	ULocalLightComponent* LocalLightComponent = CastChecked<ULocalLightComponent>(Component);
	bAffectsWorld = LocalLightComponent->bAffectsWorld;
	bSourceComponentIsVisible = LocalLightComponent->IsVisible() && LocalLightComponent->GetOwner() && !LocalLightComponent->GetOwner()->IsHidden();
}
#endif

void FFastGeoLocalLightComponent::ForEachMaterial(TFunctionRef<void(UMaterialInterface*, bool bIsNaniteOverride)> Func) const
{
	const FLocalLightSceneProxyDesc& SceneProxyDesc = GetLocalLightSceneProxyDesc();
	if (SceneProxyDesc.LightFunctionMaterial)
	{
		Func(SceneProxyDesc.LightFunctionMaterial, false);
	}
}

void FFastGeoLocalLightComponent::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	// Serialize persistent data
	Ar << bAffectsWorld;
	Ar << bSourceComponentIsVisible;

	// Serialize persistent data from FLocalLightSceneProxyDesc
	FLocalLightSceneProxyDesc& SceneProxyDesc = GetLocalLightSceneProxyDesc();
	SceneProxyDesc.Serialize(Ar);

	if (Ar.IsPersistent() && Ar.IsLoading())
	{
		// Initialize LightComponentId as it's not serialized
		SceneProxyDesc.LightComponentId = FLightComponentId::GetNextId();
	}
}

bool FFastGeoLocalLightComponent::ShouldComponentAddToRenderScene() const
{
	return Super::ShouldComponentAddToRenderScene() && bAffectsWorld && bSourceComponentIsVisible && bIsVisible;
}

void FFastGeoLocalLightComponent::CreateRenderState(FRegisterComponentContext* Context)
{
	InitializeSceneProxyDescDynamicProperties();

	FWriteScopeLock WriteLock(*Lock.Get());
	if (SceneProxy)
	{
		// Already created: the game thread recreated the light before the async render state job reached it.
		check(ProxyState == EProxyCreationState::Created);
		return;
	}

	if (!ShouldComponentAddToRenderScene())
	{
		// Also drops a proxy an async render state job built before the light stopped being visible.
		delete PendingSceneProxy;
		PendingSceneProxy = nullptr;
		ProxyState = EProxyCreationState::None;
		bRenderStateDirty = false;
		return;
	}

	// Build the proxy, unless an async render state job already did and has not completed yet: then only its publication is left.
	if (!PendingSceneProxy)
	{
		check(ProxyState == EProxyCreationState::None || ProxyState == EProxyCreationState::Delayed);
		bRenderStateDirty = false;

		ESceneProxyCreationError Error = ESceneProxyCreationError::None;
		PendingSceneProxy = CreateSceneProxy(Error);
		if (!PendingSceneProxy)
		{
			ProxyState = Error == ESceneProxyCreationError::WaitingPSOs ? EProxyCreationState::Delayed : EProxyCreationState::None;
			return;
		}
		ProxyState = EProxyCreationState::Creating;
	}

	// An async render state job stops here: it cannot write the light state stream, so the light stays in Creating until
	// FinishCreateRenderState_GameThread publishes the proxy when the job completes.
	if (UE::StateStream::FGameProducerType::IsProducerThread())
	{
		PublishSceneProxy();
	}
}

void FFastGeoLocalLightComponent::FinishCreateRenderState_GameThread()
{
	FWriteScopeLock WriteLock(*Lock.Get());

	// Nothing to do when the job did not build a proxy, or when the game thread destroyed or published it since.
	if (PendingSceneProxy)
	{
		PublishSceneProxy();
	}
}

void FFastGeoLocalLightComponent::PublishSceneProxy()
{
	check(UE::StateStream::FGameProducerType::IsProducerThread());
	check(PendingSceneProxy && !SceneProxy && ProxyState == EProxyCreationState::Creating);

	FLightSceneProxy* BuiltSceneProxy = PendingSceneProxy;
	PendingSceneProxy = nullptr;
	ProxyState = EProxyCreationState::None;

	UWorld* World = GetWorld();
	if (!World)
	{
		// UE::StateStream::Light::CreateSceneProxy returns before taking the proxy when there is no world.
		delete BuiltSceneProxy;
		return;
	}

	// Creates the light's entity and gives it the proxy; FLightSceneExtension adds the light when it consumes the entity.
	// Without an entity (no state stream, or a scene with no renderer) the utility deletes the proxy and leaves SceneProxy null.
	UE::StateStream::Light::CreateSceneProxy(World, StateStreamHandle, SceneProxy, GetLocalLightSceneProxyDesc().LightComponentId, [BuiltSceneProxy]()
	{
		return BuiltSceneProxy;
	}, UE::StateStream::GetSourceTypeId<FFastGeoLocalLightComponent>());
	if (SceneProxy)
	{
		// The transform is the one thing no proxy constructor takes; the renderer stamps it before adding the light.
		PublishLightTransform();
		ProxyState = EProxyCreationState::Created;
	}
}

FLightSceneProxy* FFastGeoLocalLightComponent::CreateSceneProxy(ESceneProxyCreationError& OutError)
{
	check(ShouldComponentAddToRenderScene());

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
	FSceneInterface* Scene = GetScene();
	check(Scene);
	FLocalLightSceneProxyDesc& SceneProxyDesc = GetLocalLightSceneProxyDesc();
	SceneProxyDesc.SceneInterface = Scene;
	return CreateTypedSceneProxy();
}

void FFastGeoLocalLightComponent::DestroyRenderState(FFastGeoDestroyRenderStateContext* Context)
{
	FWriteScopeLock WriteLock(*Lock.Get());
	if (PendingSceneProxy)
	{
		// Built by an async render state job and never published: no scene knows the light, so any thread can drop it.
		check(ProxyState == EProxyCreationState::Creating);
		delete PendingSceneProxy;
		PendingSceneProxy = nullptr;
		ProxyState = EProxyCreationState::None;
		bRenderStateDirty = false;
	}
	else if (SceneProxy)
	{
		check(ProxyState == EProxyCreationState::Created);
		if (!UE::StateStream::FGameProducerType::IsProducerThread())
		{
			// An async render state job cannot write the light state stream: the light stays created until
			// FinishDestroyRenderState_GameThread releases it when the job completes.
			return;
		}

		// FLightSceneExtension removes the light and deletes the proxy when it consumes the deletion.
		UE::StateStream::Light::ReleaseSceneProxy(StateStreamHandle, SceneProxy, []() {});
		ProxyState = EProxyCreationState::None;
		bRenderStateDirty = false;
	}
	else
	{
		check(ProxyState == EProxyCreationState::None || ProxyState == EProxyCreationState::Delayed);
		ProxyState = EProxyCreationState::None;
		bRenderStateDirty = false;
	}
}

void FFastGeoLocalLightComponent::FinishDestroyRenderState_GameThread()
{
	// Releases the light a destroy job left created; nothing to do when the job, or the game thread since, already destroyed it.
	DestroyRenderState(nullptr);
}

void FFastGeoLocalLightComponent::PublishLightTransform() const
{
	// At commit from closed (AutoRTFM) code, after the entity creation it follows.
	UE::StateStream::Light::ModifyComponentData(GetStateStreamHandle(), [this](UE::StateStream::Light::FTransformComponent& ComponentData)
	{
		// No scale: the light math treats LightToWorld as rigid (see UE::StateStream::Light::FTransformComponent) and the radius carries the size.
		ComponentData.LightToWorld = WorldTransform.ToMatrixNoScale();
		ComponentData.Position = FVector4(WorldTransform.GetLocation(), 1.0);
	});
}

void FFastGeoLocalLightComponent::InitializeSceneProxyDescDynamicProperties()
{
	UpdateVisibilityInternal();
}

void FFastGeoLocalLightComponent::UpdateVisibility()
{
	if (UpdateVisibilityInternal())
	{
		MarkRenderStateDirty(true);
	}
}

bool FFastGeoLocalLightComponent::UpdateVisibilityInternal()
{
	bool bOldIsVisible = bIsVisible;
#if !UE_BUILD_SHIPPING
	bIsVisible = UFastGeoWorldSubsystem::IsFastGeoVisible();
#else
	bIsVisible = true;
#endif
	return bIsVisible != bOldIsVisible;
}

#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
bool FFastGeoLocalLightComponent::ShouldPrecachePSOs() const
{
	if (!Super::ShouldPrecachePSOs())
	{
		return false;
	}

	const FLocalLightSceneProxyDesc& SceneProxyDesc = GetLocalLightSceneProxyDesc();
	return SceneProxyDesc.LightFunctionMaterial && !SceneProxyDesc.LightFunctionMaterial->HasAnyFlags(RF_NeedPostLoad);
}

void FFastGeoLocalLightComponent::PrecachePSOs_Concurrent()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FFastGeoLocalLightComponent::PrecachePSOs_Concurrent);
	if (!ShouldPrecachePSOs())
	{
		return;
	}

	FPSOPrecacheParams PSOPrecacheParams;
	FPSOPrecacheVertexFactoryDataList VertexFactoryDataList;
	VertexFactoryDataList.Add(FPSOPrecacheVertexFactoryData(&FLocalVertexFactory::StaticType));

	// Immediately create at high priority and thus doesn't need boosting anymore
	TArray<FMaterialPSOPrecacheRequestID> MaterialPSOPrecacheRequestIDs;
	FLocalLightSceneProxyDesc& SceneProxyDesc = GetLocalLightSceneProxyDesc();
	FGraphEventArray PSOPrecacheCompileEvents = SceneProxyDesc.LightFunctionMaterial->PrecachePSOs(VertexFactoryDataList, PSOPrecacheParams, EPSOPrecachePriority::High, MaterialPSOPrecacheRequestIDs);

	auto OnPrecacheFinishedGT = [WeakComponent = FWeakFastGeoComponent(this)]()
	{
		if (FFastGeoLocalLightComponent* Component = WeakComponent.Get<FFastGeoLocalLightComponent>())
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