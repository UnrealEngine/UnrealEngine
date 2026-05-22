// Copyright Epic Games, Inc. All Rights Reserved.

#include "DynamicWindSubsystem.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "DynamicWindData.h"
#include "DynamicWindProvider.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/World.h"
#include "RenderingThread.h"
#include "ScenePrivate.h"
#include "SceneInterface.h"
#include "UObject/UObjectIterator.h"

namespace
{
	TAutoConsoleVariable<bool> CVarDynamicWindEnable(
		TEXT("DynamicWind.Enable"),
		true,
		TEXT("Whether or not to enable the dynamic wind subsystem"),
		ECVF_RenderThreadSafe | ECVF_ReadOnly);

	TAutoConsoleVariable<bool> CVarDynamicWindEnableForceSimulation(
		TEXT("DynamicWind.Force.Enable"),
		true,
		TEXT("Whether to register the dynamic wind subsystem's component delegates and run ")
		TEXT("the force / push-capsule simulation pipeline. Read-only because the delegates ")
		TEXT("are bound at subsystem PostInitialize and not torn down later."),
		ECVF_ReadOnly);
}

//
// Subsystem lifecycle
//

bool UDynamicWindSubsystem::IsEnabled()
{
	return CVarDynamicWindEnable.GetValueOnAnyThread();
}

bool UDynamicWindSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return IsEnabled();
}

void UDynamicWindSubsystem::PostInitialize()
{
	Super::PostInitialize();

	if (UWorld* World = GetWorld())
	{
		CreateTransformProvider(*World);
	}

	// Component-side provider promotion (and the catch-up walk that promotes already-
	// registered components). Only runs in worlds where transient swaps cannot leak into
	// saved data: Game (cooked / standalone) and PIE. The base wind path keeps working
	// in editor preview / inactive worlds via the static UDynamicWindData asset.
	const UWorld* World = GetWorld();
	const bool bShouldPromoteComponents = World
		&& (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE)
		&& CVarDynamicWindEnableForceSimulation.GetValueOnGameThread();

	if (bShouldPromoteComponents)
	{
		OnRegisteredHandle               = UInstancedSkinnedMeshComponent::OnRegistered.AddUObject(this, &UDynamicWindSubsystem::OnComponentRegistered);
		OnUnregisteredHandle             = UInstancedSkinnedMeshComponent::OnUnregistered.AddUObject(this, &UDynamicWindSubsystem::OnComponentUnregistered);
		OnTransformProviderChangedHandle = UInstancedSkinnedMeshComponent::OnTransformProviderChanged.AddUObject(this, &UDynamicWindSubsystem::OnComponentSetTransformProvider);

		for (TObjectIterator<UInstancedSkinnedMeshComponent> It; It; ++It)
		{
			if (It->GetWorld() != World)
			{
				continue;
			}
			OnComponentRegistered(*It);
		}
	}

#if WITH_EDITOR
	OnPreRecreateScene = FWorldDelegates::OnPreRecreateScene.AddLambda(
		[this](UWorld* InWorld)
		{
			if (InWorld == GetWorld())
			{
				ReleaseTransformProvider();
			}
		});

	OnPostRecreateScene = FWorldDelegates::OnPostRecreateScene.AddLambda(
		[this](UWorld* InWorld)
		{
			if (InWorld == GetWorld())
			{
				CreateTransformProvider(*InWorld);
			}
		});
#endif
}

void UDynamicWindSubsystem::PreDeinitialize()
{
	if (OnRegisteredHandle.IsValid())
	{
		UInstancedSkinnedMeshComponent::OnRegistered.Remove(OnRegisteredHandle);
		OnRegisteredHandle.Reset();
	}

	if (OnUnregisteredHandle.IsValid())
	{
		UInstancedSkinnedMeshComponent::OnUnregistered.Remove(OnUnregisteredHandle);
		OnUnregisteredHandle.Reset();
	}

	if (OnTransformProviderChangedHandle.IsValid())
	{
		UInstancedSkinnedMeshComponent::OnTransformProviderChanged.Remove(OnTransformProviderChangedHandle);
		OnTransformProviderChangedHandle.Reset();
	}

	Forces.Reset();
	PushCapsules.Reset();
	DataInstanceToComponents.Reset();
	AssetToDataInstance.Reset();

	ReleaseTransformProvider();

#if WITH_EDITOR
	if (OnPreRecreateScene.IsValid())
	{
		FWorldDelegates::OnPreRecreateScene.Remove(OnPreRecreateScene);
		OnPreRecreateScene.Reset();
	}

	if (OnPostRecreateScene.IsValid())
	{
		FWorldDelegates::OnPostRecreateScene.Remove(OnPostRecreateScene);
		OnPostRecreateScene.Reset();
	}
#endif

	Super::PreDeinitialize();
}

//
// Wind parameters
//

float UDynamicWindSubsystem::GetBlendedWindAmplitude() const
{
	return TransformProvider.IsValid() ? TransformProvider->GetBlendedWindAmplitude() : 0.0f;
}

void UDynamicWindSubsystem::UpdateWindParameters(const FDynamicWindParameters& Parameters)
{
	if (!TransformProvider.IsValid())
	{
		return;
	}

	ENQUEUE_RENDER_COMMAND(DynamicWindUpdateParameters)(
		[Provider = TransformProvider, Parameters](FRHICommandListImmediate&)
		{
			Provider->UpdateParameters(Parameters);
		});
}

//
// DataInstance lifetime
//

UDynamicWindDataInstance* UDynamicWindSubsystem::GetOrCreateDataInstance(UDynamicWindData* ParentData, USkinnedAsset* SkinnedAsset)
{
	if (!IsValid(ParentData) || !IsValid(SkinnedAsset))
	{
		return nullptr;
	}

	const TWeakObjectPtr<USkinnedAsset> WeakAsset(SkinnedAsset);
	if (TObjectPtr<UDynamicWindDataInstance>* Existing = AssetToDataInstance.Find(WeakAsset))
	{
		if (IsValid(*Existing))
		{
			return *Existing;
		}
		AssetToDataInstance.Remove(WeakAsset);
	}

	UDynamicWindDataInstance* DataInstance = UDynamicWindDataInstance::Create(this, ParentData, SkinnedAsset);
	if (DataInstance)
	{
		AssetToDataInstance.Add(WeakAsset, DataInstance);
	}
	return DataInstance;
}

void UDynamicWindSubsystem::ReleaseDataInstanceIfEmpty(UDynamicWindDataInstance* DataInstance)
{
	if (!DataInstance)
	{
		return;
	}

	TSet<TWeakObjectPtr<UInstancedSkinnedMeshComponent>>* ComponentSet = DataInstanceToComponents.Find(DataInstance);
	if (ComponentSet && !ComponentSet->IsEmpty())
	{
		return;
	}

	if (ComponentSet)
	{
		DataInstanceToComponents.Remove(DataInstance);
	}

	if (USkinnedAsset* Asset = DataInstance->GetSkinnedAsset())
	{
		AssetToDataInstance.Remove(TWeakObjectPtr<USkinnedAsset>(Asset));
	}
}

//
// Component lifecycle
//

void UDynamicWindSubsystem::OnComponentRegistered(UInstancedSkinnedMeshComponent* Component)
{
	if (!IsValid(Component) || Component->GetWorld() != GetWorld())
	{
		return;
	}

	UTransformProviderData* CurrentProvider = Component->GetTransformProvider();

	// UDynamicWindDataInstance inherits from UDynamicWindData; reject already-promoted
	// components so we don't loop back and double-register.
	if (Cast<UDynamicWindDataInstance>(CurrentProvider))
	{
		return;
	}

	UDynamicWindData* WindData = Cast<UDynamicWindData>(CurrentProvider);
	if (!WindData)
	{
		return;
	}

	USkinnedAsset* SkinnedAsset = Component->GetSkinnedAsset();
	if (!IsValid(SkinnedAsset))
	{
		return;
	}

	UDynamicWindDataInstance* DataInstance = GetOrCreateDataInstance(WindData, SkinnedAsset);
	if (!DataInstance)
	{
		return;
	}

	DataInstanceToComponents.FindOrAdd(DataInstance).Add(Component);
	Component->SetTransformProvider(DataInstance);
	DataInstance->AddComponentId(Component->GetPrimitiveSceneId());
}

void UDynamicWindSubsystem::OnComponentUnregistered(UInstancedSkinnedMeshComponent* Component)
{
	if (!Component || Component->GetWorld() != GetWorld())
	{
		return;
	}

	UDynamicWindDataInstance* DataInstance = Cast<UDynamicWindDataInstance>(Component->GetTransformProvider());
	if (!DataInstance)
	{
		return;
	}

	DataInstance->RemoveComponentId(Component->GetPrimitiveSceneId());

	if (TSet<TWeakObjectPtr<UInstancedSkinnedMeshComponent>>* ComponentSet = DataInstanceToComponents.Find(DataInstance))
	{
		ComponentSet->Remove(Component);
	}
	ReleaseDataInstanceIfEmpty(DataInstance);
}

void UDynamicWindSubsystem::OnComponentSetTransformProvider(UInstancedSkinnedMeshComponent* Component, UTransformProviderData* NewProvider)
{
	if (!IsValid(Component) || Component->GetWorld() != GetWorld())
	{
		return;
	}

	// Subsystem-initiated swaps assign a DataInstance — recursion guard.
	if (Cast<UDynamicWindDataInstance>(NewProvider))
	{
		return;
	}

	// The provider swap has already happened on the component side, so reading the old
	// DataInstance off the component would return the *new* provider. Find the previous
	// DataInstance via our own tracking and release the reference before tearing down
	// component state.
	for (auto It = DataInstanceToComponents.CreateIterator(); It; ++It)
	{
		if (UDynamicWindDataInstance* PreviousDataInstance = It->Key.Get())
		{
			if (It->Value.Remove(Component) > 0)
			{
				PreviousDataInstance->RemoveComponentId(Component->GetPrimitiveSceneId());
				ReleaseDataInstanceIfEmpty(PreviousDataInstance);
				break;
			}
		}
	}

	if (Cast<UDynamicWindData>(NewProvider))
	{
		OnComponentRegistered(Component);
	}
}

//
// Forces
//

void UDynamicWindSubsystem::PushForcesToProvider()
{
	if (!TransformProvider.IsValid())
	{
		return;
	}

	TArray<FDynamicWindForce> Snapshot;
	Snapshot.Reserve(Forces.Num());
	for (TSparseArray<FForceSlot>::TConstIterator It(Forces); It; ++It)
	{
		const FDynamicWindForceParameters& Src = It->Data;
		FDynamicWindForce& Dst = Snapshot.AddDefaulted_GetRef();
		Dst.Origin       = FVector3f(Src.Origin);
		Dst.Strength     = Src.Strength;
		Dst.Radius       = Src.Radius;
		Dst.FalloffPower = Src.FalloffPower;
	}

	ENQUEUE_RENDER_COMMAND(DynamicWindUpdateForces)(
		[Provider = TransformProvider, Snap = MoveTemp(Snapshot)](FRHICommandListImmediate&) mutable
		{
			Provider->SetForces(MoveTemp(Snap));
		});
}

FDynamicWindForceHandle UDynamicWindSubsystem::RegisterForce(const FDynamicWindForceParameters& Params)
{
	FForceSlot Slot;
	Slot.Data = Params;
	const int32 Index = Forces.Emplace(MoveTemp(Slot));
	PushForcesToProvider();
	return FDynamicWindForceHandle(Index, Forces[Index].Generation);
}

void UDynamicWindSubsystem::UpdateForce(FDynamicWindForceHandle Handle, const FDynamicWindForceParameters& Params)
{
	if (!Forces.IsValidIndex(Handle.Index) || Forces[Handle.Index].Generation != Handle.Generation)
	{
		return;
	}
	Forces[Handle.Index].Data = Params;
	PushForcesToProvider();
}

void UDynamicWindSubsystem::ReleaseForce(FDynamicWindForceHandle Handle)
{
	if (!Forces.IsValidIndex(Handle.Index) || Forces[Handle.Index].Generation != Handle.Generation)
	{
		return;
	}
	++Forces[Handle.Index].Generation; // invalidate any outstanding handles
	Forces.RemoveAt(Handle.Index);
	PushForcesToProvider();
}

//
// Push capsules
//

void UDynamicWindSubsystem::PushCapsulesToProvider()
{
	if (!TransformProvider.IsValid())
	{
		return;
	}

	TArray<FDynamicWindPushCapsule> Snapshot;
	Snapshot.Reserve(PushCapsules.Num());
	for (TSparseArray<FPushCapsuleSlot>::TConstIterator It(PushCapsules); It; ++It)
	{
		const FDynamicWindPushCapsuleParameters& Src = It->Data;
		FDynamicWindPushCapsule& Dst = Snapshot.AddDefaulted_GetRef();
		Dst.A                  = FVector3f(Src.A);
		Dst.B                  = FVector3f(Src.B);
		Dst.Radius             = Src.Radius;
		Dst.Strength           = Src.Strength;
		Dst.PenetrationFalloff = Src.PenetrationFalloff;
	}

	ENQUEUE_RENDER_COMMAND(DynamicWindUpdatePushCapsules)(
		[Provider = TransformProvider, Snap = MoveTemp(Snapshot)](FRHICommandListImmediate&) mutable
		{
			Provider->SetPushCapsules(MoveTemp(Snap));
		});
}

FDynamicWindPushCapsuleHandle UDynamicWindSubsystem::RegisterPushCapsule(const FDynamicWindPushCapsuleParameters& Params)
{
	FPushCapsuleSlot Slot;
	Slot.Data = Params;
	const int32 Index = PushCapsules.Emplace(MoveTemp(Slot));
	PushCapsulesToProvider();
	return FDynamicWindPushCapsuleHandle(Index, PushCapsules[Index].Generation);
}

void UDynamicWindSubsystem::UpdatePushCapsule(FDynamicWindPushCapsuleHandle Handle, const FDynamicWindPushCapsuleParameters& Params)
{
	if (!PushCapsules.IsValidIndex(Handle.Index) || PushCapsules[Handle.Index].Generation != Handle.Generation)
	{
		return;
	}
	PushCapsules[Handle.Index].Data = Params;
	PushCapsulesToProvider();
}

void UDynamicWindSubsystem::ReleasePushCapsule(FDynamicWindPushCapsuleHandle Handle)
{
	if (!PushCapsules.IsValidIndex(Handle.Index) || PushCapsules[Handle.Index].Generation != Handle.Generation)
	{
		return;
	}
	++PushCapsules[Handle.Index].Generation;
	PushCapsules.RemoveAt(Handle.Index);
	PushCapsulesToProvider();
}

//
// TransformProvider lifecycle
//

void UDynamicWindSubsystem::CreateTransformProvider(UWorld& World)
{
	if (FSceneInterface* Scene = World.Scene)
	{
		if (FScene* RenderScene = Scene->GetRenderScene())
		{
			TransformProvider = MakeShared<FDynamicWindTransformProvider, ESPMode::ThreadSafe>(*RenderScene);

			ENQUEUE_RENDER_COMMAND(RegisterDynamicWindProvider)(
				[ProviderToRegister = TransformProvider](FRHICommandListImmediate&)
				{
					ProviderToRegister->Register();
				});
		}
	}
}

void UDynamicWindSubsystem::ReleaseTransformProvider()
{
	if (TransformProvider.IsValid())
	{
		ENQUEUE_RENDER_COMMAND(UnregisterAndDestroyDynamicWindProvider)(
			[ProviderToDestroy = MoveTemp(TransformProvider)](FRHICommandListImmediate&) mutable
			{
				ProviderToDestroy->Unregister();
				ProviderToDestroy.Reset();
			});
	}
}