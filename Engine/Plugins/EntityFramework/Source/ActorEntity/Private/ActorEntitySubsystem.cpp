// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ActorEntitySubsystem.h"
#include "ActorEntityComponent.h"
#include "Bridges/LandscapeComponentBridge.h"
#include "Bridges/ParticleSystemComponentBridge.h"
#include "Bridges/PhysicsComponentBridge.h"
#include "Bridges/PhysicsQueryConvertor.h"
#include "Bridges/PossessableComponentBridge.h"
#include "Bridges/SoundComponentBridge.h"
#include "Bridges/StaticMeshComponentBridge.h"
#include "Bridges/TagComponentBridge.h"
#include "Bridges/TransformComponentBridge.h"
#include "Components/AudioComponent.h"
#include "Components/ComponentLifecycle.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FXSystemComponent.h"
#include "Entity.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "LevelEntity.h"
#include "PhysicsSceneComponent.h"
#include "PossessableComponent.h"
#include "SimulationEntity.h"
#include "TransformEntityComponent.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#if WITH_EDITOR
#include "CoreGlobals.h"
#include "Misc/TransactionObjectEvent.h"
#endif

#include "SceneGraph.transform_bridge_origin.gen.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ActorEntitySubsystem)

DECLARE_LOG_CATEGORY_EXTERN(LogActorEntitySubsystem, Log, All);
DEFINE_LOG_CATEGORY(LogActorEntitySubsystem);

UActorEntitySubsystem* UActorEntitySubsystem::Get(const UObject* WorldContextObject)
{
	UWorld* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UActorEntitySubsystem>() : nullptr;
}

namespace ActorEntityTransformPolicyPrivate
{
	using UE::EPredictsTransformAccessPolicy;

	// With no explicit contribution, the live global is the whole policy. Floors 0 and 4 need no extra states.
	static constexpr EPredictsTransformAccessPolicy SelectPolicy(bool bUsesGlobal, int32 ExplicitPolicy)
	{
		if (!bUsesGlobal)
		{
			return static_cast<EPredictsTransformAccessPolicy>(ExplicitPolicy + static_cast<int32>(EPredictsTransformAccessPolicy::Proceed));
		}
		if (ExplicitPolicy <= 0)
		{
			return EPredictsTransformAccessPolicy::BridgeDefault;
		}
		if (ExplicitPolicy == 4)
		{
			return EPredictsTransformAccessPolicy::RuntimeError;
		}
		return static_cast<EPredictsTransformAccessPolicy>(ExplicitPolicy - 1 + static_cast<int32>(EPredictsTransformAccessPolicy::BridgeDefaultAtLeastWarn));
	}

	static_assert(SelectPolicy(false, 0) == EPredictsTransformAccessPolicy::Proceed);
	static_assert(SelectPolicy(false, 1) == EPredictsTransformAccessPolicy::Warn);
	static_assert(SelectPolicy(false, 2) == EPredictsTransformAccessPolicy::Skip);
	static_assert(SelectPolicy(false, 3) == EPredictsTransformAccessPolicy::Abort);
	static_assert(SelectPolicy(false, 4) == EPredictsTransformAccessPolicy::RuntimeError);
	static_assert(SelectPolicy(true, -1) == EPredictsTransformAccessPolicy::BridgeDefault);
	static_assert(SelectPolicy(true, 0) == EPredictsTransformAccessPolicy::BridgeDefault);
	static_assert(SelectPolicy(true, 1) == EPredictsTransformAccessPolicy::BridgeDefaultAtLeastWarn);
	static_assert(SelectPolicy(true, 2) == EPredictsTransformAccessPolicy::BridgeDefaultAtLeastSkip);
	static_assert(SelectPolicy(true, 3) == EPredictsTransformAccessPolicy::BridgeDefaultAtLeastAbort);
	static_assert(SelectPolicy(true, 4) == EPredictsTransformAccessPolicy::RuntimeError);

	static int32 GPredictsPawnTransformReadPolicy = 0;
	static FAutoConsoleVariableRef CVarPredictsPawnTransformReadPolicy(TEXT("SceneGraph.Predicts.PawnTransformRead"), GPredictsPawnTransformReadPolicy,
		TEXT("What a client <predicts> read of a pawn's actor-bridged root transform does unless its actor rule sets a read policy: -1 follows SceneGraph.Predicts.TransformBridgeRead, 0 proceeds, 1 proceeds with a warning, 2 reads as the identity transform with a warning, 3 aborts the client prediction, 4 raises a Verse runtime error. ")
		TEXT("Snapshotted when the pawn's root is bridged."),
		ECVF_Default);
}

void UActorEntitySubsystem::UpdateTransformBridgePolicies(const TWeakObjectPtr<verse::transform_component>& Transform, const FTransformBridgeBindings& State)
{
	if (verse::transform_component* Component = Transform.Get())
	{
		int32 ReadPolicy = -1;
		int32 WritePolicy = -1;
		bool bGlobalRead = false;
		bool bGlobalWrite = false;
		for (const FTransformBridgeBinding& Binding : State.Bindings)
		{
			ReadPolicy = FMath::Max(ReadPolicy, Binding.ReadPolicy);
			WritePolicy = FMath::Max(WritePolicy, Binding.WritePolicy);
			bGlobalRead |= Binding.ReadPolicy == -1;
			bGlobalWrite |= Binding.WritePolicy == -1;
		}
		Component->SetPredictsTransformAccessPolicies(State.Bindings.IsEmpty() ? State.SavedReadPolicy : ActorEntityTransformPolicyPrivate::SelectPolicy(bGlobalRead, ReadPolicy),
			State.Bindings.IsEmpty() ? State.SavedWritePolicy : ActorEntityTransformPolicyPrivate::SelectPolicy(bGlobalWrite, WritePolicy));
	}
}

bool UActorEntitySubsystem::IsTransformBridgedTo(const verse::transform_component& Transform, const USceneComponent& SceneComponent) const
{
	if (bDeinitializingTransformBridges)
	{
		return false;
	}
	if (const FTransformBridgeBindings* State = TransformBridgeBindings.Find(const_cast<verse::transform_component*>(&Transform)))
	{
		for (const FTransformBridgeBinding& Binding : State->Bindings)
		{
			if (const UActorEntityComponent* Owner = Binding.Owner.Get(); Owner && !Owner->IsDestroyingTransformBridges() && IsValid(Owner->GetOwner()))
			{
				if (const TSharedPtr<FTransformComponentBridge> Bridge = Binding.Bridge.Pin(); Bridge.IsValid() && Bridge->IsBoundTo(Transform, SceneComponent, *Owner, Binding.Token))
				{
					return true;
				}
			}
		}
	}
	return false;
}

uint64 UActorEntitySubsystem::ClaimTransformBridge(verse::transform_component& Transform, USceneComponent& SceneComponent, UActorEntityComponent& Owner, const TSharedRef<FTransformComponentBridge>& Bridge)
{
	if (!IsInGameThread())
	{
		return 0;
	}
	if (bDeinitializingTransformBridges || Owner.IsDestroyingTransformBridges() || !IsValid(&Owner) || !IsValid(Owner.GetOwner())
		|| Owner.HasAnyInternalFlags(EInternalObjectFlags::AsyncLoadingPhase1)
		|| !IsValid(&SceneComponent) || SceneComponent.IsUnreachable() || SceneComponent.IsBeingDestroyed()
		|| SceneComponent.HasAnyFlags(RF_BeginDestroyed) || SceneComponent.HasAnyInternalFlags(EInternalObjectFlags::AsyncLoadingPhase1)
		|| DestroyingTransformBridgeScenes.Contains(&SceneComponent))
	{
		return 0;
	}

	// Tokens are never recycled, so a late release cannot match a subsequent binding.
	if (!ensureMsgf(NextTransformBridgeBinding != MAX_uint64, TEXT("Transform bridge binding tokens exhausted")))
	{
		return 0;
	}
	const uint64 Token = ++NextTransformBridgeBinding;
	const FActorEntityInteropRules* Rules = FindInteropRulesForActor(Owner.GetOwner());
	int32 ReadPolicy = Rules ? FMath::Clamp(Rules->PredictsTransformBridgeReadPolicy, -1, 4) : -1;
	if (const APawn* Pawn = Cast<APawn>(Owner.GetOwner()); Pawn && ReadPolicy == -1 && Pawn->GetRootComponent() == &SceneComponent)
	{
		ReadPolicy = FMath::Clamp(ActorEntityTransformPolicyPrivate::GPredictsPawnTransformReadPolicy, -1, 4);
	}
	FTransformBridgeBindings& State = TransformBridgeBindings.FindOrAdd(&Transform);
	if (State.Bindings.IsEmpty())
	{
		Transform.GetPredictsTransformAccessPolicies(State.SavedReadPolicy, State.SavedWritePolicy);
	}
	State.Bindings.Add({Token, &Owner, &SceneComponent, Bridge, ReadPolicy, Rules ? FMath::Clamp(Rules->PredictsTransformBridgeWritePolicy, -1, 4) : -1});
	OwnedTransformBridgeBindings.FindOrAdd(&Owner).Add(Token, &Transform);
	SceneTransformBridgeBindings.FindOrAdd(&SceneComponent).Add({Token, &Transform, &Owner});
	UpdateTransformBridgePolicies(&Transform, State);
	return Token;
}

bool UActorEntitySubsystem::ReleaseTransformBridge(const TWeakObjectPtr<verse::transform_component>& Transform, const TWeakObjectPtr<UActorEntityComponent>& Owner, uint64 Binding)
{
	// Bulk owner teardown removes these exact tokens before invoking retained bridges.
	const FOwnedTransformBridgeBindings* CurrentOwnedBindings = OwnedTransformBridgeBindings.Find(Owner);
	const TWeakObjectPtr<verse::transform_component>* CurrentTransform = CurrentOwnedBindings ? CurrentOwnedBindings->Find(Binding) : nullptr;
	if (!CurrentTransform || !CurrentTransform->HasSameIndexAndSerialNumber(Transform))
	{
		return false;
	}
	if (FOwnedTransformBridgeBindings* OwnedBindings = OwnedTransformBridgeBindings.Find(Owner))
	{
		if (const TWeakObjectPtr<verse::transform_component>* OwnedTransform = OwnedBindings->Find(Binding);
			OwnedTransform && OwnedTransform->HasSameIndexAndSerialNumber(Transform))
		{
			OwnedBindings->Remove(Binding);
		}
		if (OwnedBindings->IsEmpty())
		{
			OwnedTransformBridgeBindings.Remove(Owner);
		}
	}
	if (FTransformBridgeBindings* State = TransformBridgeBindings.Find(Transform))
	{
		const int32 BindingIndex = State->Bindings.IndexOfByPredicate([&Owner, Binding](const FTransformBridgeBinding& Entry)
		{
			return Entry.Token == Binding && Entry.Owner.HasSameIndexAndSerialNumber(Owner);
		});
		if (BindingIndex != INDEX_NONE)
		{
			RemoveSceneTransformBridgeBinding(State->Bindings[BindingIndex].SceneComponent, Transform, Owner, Binding);
			State->Bindings.RemoveAtSwap(BindingIndex, EAllowShrinking::No);
			UpdateTransformBridgePolicies(Transform, *State);
			if (State->Bindings.IsEmpty())
			{
				TransformBridgeBindings.Remove(Transform);
			}
			return true;
		}
	}
	return false;
}

void UActorEntitySubsystem::ReleaseTransformBridges(const UActorEntityComponent& Owner)
{
	const TWeakObjectPtr<UActorEntityComponent> OwnerIdentity(const_cast<UActorEntityComponent*>(&Owner));
#if WITH_EDITOR
	FOwnedSuspendedTransformBridges SuspendedBindings;
	if (OwnedSuspendedTransformBridges.RemoveAndCopyValue(OwnerIdentity, SuspendedBindings))
	{
		for (const auto& SuspendedBinding : SuspendedBindings)
		{
			CancelTransformBridgeRestoration(SuspendedBinding.Value, OwnerIdentity, SuspendedBinding.Key);
		}
	}
#endif
	FOwnedTransformBridgeBindings OwnedBindings;
	if (!OwnedTransformBridgeBindings.RemoveAndCopyValue(OwnerIdentity, OwnedBindings))
	{
		return;
	}

	struct FReleasedBinding
	{
		TWeakObjectPtr<verse::transform_component> Transform;
		TWeakObjectPtr<USceneComponent> SceneComponent;
		uint64 Token;
		TSharedPtr<FTransformComponentBridge> Bridge;
	};
	TArray<FReleasedBinding> ReleasedBindings;
	// Remove only the snapshot's claims, once per transform, before UnBind can reenter the registry.
	TSet<TWeakObjectPtr<verse::transform_component>, TWeakObjectPtrSetKeyFuncs<TWeakObjectPtr<verse::transform_component>>> ReleasedTransforms;
	for (const auto& OwnedBinding : OwnedBindings)
	{
		if (ReleasedTransforms.Contains(OwnedBinding.Value))
		{
			continue;
		}
		ReleasedTransforms.Add(OwnedBinding.Value);
		if (FTransformBridgeBindings* State = TransformBridgeBindings.Find(OwnedBinding.Value))
		{
			State->Bindings.RemoveAll([&OwnerIdentity, &OwnedBindings, &ReleasedBindings, Transform = OwnedBinding.Value](const FTransformBridgeBinding& Entry)
			{
				const TWeakObjectPtr<verse::transform_component>* OwnedTransform = OwnedBindings.Find(Entry.Token);
				if (Entry.Owner.HasSameIndexAndSerialNumber(OwnerIdentity) && OwnedTransform && OwnedTransform->HasSameIndexAndSerialNumber(Transform))
				{
					ReleasedBindings.Add({Transform, Entry.SceneComponent, Entry.Token, Entry.Bridge.Pin()});
					return true;
				}
				return false;
			});
			UpdateTransformBridgePolicies(OwnedBinding.Value, *State);
			if (State->Bindings.IsEmpty())
			{
				TransformBridgeBindings.Remove(OwnedBinding.Value);
			}
		}
	}
	TSet<TWeakObjectPtr<USceneComponent>, TWeakObjectPtrSetKeyFuncs<TWeakObjectPtr<USceneComponent>>> ReleasedScenes;
	for (const FReleasedBinding& ReleasedBinding : ReleasedBindings)
	{
		if (ReleasedScenes.Contains(ReleasedBinding.SceneComponent))
		{
			continue;
		}
		ReleasedScenes.Add(ReleasedBinding.SceneComponent);
		if (TArray<FSceneTransformBridgeBinding>* SceneBindings = SceneTransformBridgeBindings.Find(ReleasedBinding.SceneComponent))
		{
			SceneBindings->RemoveAll([&OwnedBindings, &OwnerIdentity](const FSceneTransformBridgeBinding& Entry)
			{
				const TWeakObjectPtr<verse::transform_component>* Transform = OwnedBindings.Find(Entry.Token);
				return Entry.Owner.HasSameIndexAndSerialNumber(OwnerIdentity) && Transform && Transform->HasSameIndexAndSerialNumber(Entry.Transform);
			});
			if (SceneBindings->IsEmpty())
			{
				SceneTransformBridgeBindings.Remove(ReleasedBinding.SceneComponent);
			}
		}
	}
	for (const FReleasedBinding& ReleasedBinding : ReleasedBindings)
	{
		if (ReleasedBinding.Bridge)
		{
			ReleasedBinding.Bridge->UnBindForDestruction(*this, ReleasedBinding.Transform, OwnerIdentity, ReleasedBinding.SceneComponent, ReleasedBinding.Token);
		}
		ReleaseTransformBridge(ReleasedBinding.Transform, OwnerIdentity, ReleasedBinding.Token);
	}
}

void UActorEntitySubsystem::RemoveSceneTransformBridgeBinding(const TWeakObjectPtr<USceneComponent>& SceneComponent, const TWeakObjectPtr<verse::transform_component>& Transform, const TWeakObjectPtr<UActorEntityComponent>& Owner, uint64 Binding)
{
	if (TArray<FSceneTransformBridgeBinding>* Bindings = SceneTransformBridgeBindings.Find(SceneComponent))
	{
		Bindings->RemoveAll([&Transform, &Owner, Binding](const FSceneTransformBridgeBinding& Entry)
		{
			return Entry.Token == Binding && Entry.Transform.HasSameIndexAndSerialNumber(Transform) && Entry.Owner.HasSameIndexAndSerialNumber(Owner);
		});
		if (Bindings->IsEmpty())
		{
			SceneTransformBridgeBindings.Remove(SceneComponent);
		}
	}
}

void UActorEntitySubsystem::OnGameThreadComponentDestructionStarted(UActorComponent& Component)
{
	check(IsInGameThread());
	USceneComponent* SceneComponent = Cast<USceneComponent>(&Component);
	if (bDeinitializingTransformBridges || !SceneComponent)
	{
		return;
	}

	const TWeakObjectPtr<USceneComponent> SceneIdentity(SceneComponent);
	TArray<FSceneTransformBridgeBinding> SceneBindings;
	if (DestroyingTransformBridgeScenes.Contains(SceneIdentity)
		|| !SceneTransformBridgeBindings.RemoveAndCopyValue(SceneIdentity, SceneBindings))
	{
		return;
	}

	// Keep only this notification's identities across UnBind, which may reenter or replace registry entries.
	DestroyingTransformBridgeScenes.Add(SceneIdentity);
#if WITH_EDITOR
	const bool bSuspendForUndo = (GUndo || GIsTransacting) && SceneComponent->HasAnyFlags(RF_Transactional)
		&& !SceneComponent->HasAnyFlags(RF_BeginDestroyed | RF_FinishDestroyed) && !SceneComponent->IsUnreachable();
#endif
	for (const FSceneTransformBridgeBinding& SceneBinding : SceneBindings)
	{
		TSharedPtr<FTransformComponentBridge> Bridge;
		if (const FTransformBridgeBindings* State = TransformBridgeBindings.Find(SceneBinding.Transform))
		{
			if (const FTransformBridgeBinding* Binding = State->Bindings.FindByPredicate([&SceneBinding, &SceneIdentity](const FTransformBridgeBinding& Entry)
				{
					return Entry.Token == SceneBinding.Token && Entry.Owner.HasSameIndexAndSerialNumber(SceneBinding.Owner)
						&& Entry.SceneComponent.HasSameIndexAndSerialNumber(SceneIdentity);
				}))
			{
				Bridge = Binding->Bridge.Pin();
			}
		}
		if (Bridge)
		{
			bool bSuspendBindingForUndo = false;
#if WITH_EDITOR
			bSuspendBindingForUndo = bSuspendForUndo && SceneBinding.Owner.IsValid() && !SceneBinding.Owner->IsDestroyingTransformBridges();
			if (bSuspendBindingForUndo)
			{
				SuspendedSceneTransformBridges.FindOrAdd(SceneIdentity).Add(SceneBinding.Token, {SceneBinding.Transform, SceneBinding.Owner, Bridge});
				OwnedSuspendedTransformBridges.FindOrAdd(SceneBinding.Owner).Add(SceneBinding.Token, SceneIdentity);
			}
#endif
			if (!Bridge->UnBindForDestruction(*this, SceneBinding.Transform, SceneBinding.Owner, SceneIdentity, SceneBinding.Token, bSuspendBindingForUndo))
			{
#if WITH_EDITOR
				CancelTransformBridgeRestoration(SceneIdentity, SceneBinding.Owner, SceneBinding.Token);
#endif
			}
		}
		// An expired or already-unbound bridge must not retain its old policy contribution either.
		ReleaseTransformBridge(SceneBinding.Transform, SceneBinding.Owner, SceneBinding.Token);
	}
	DestroyingTransformBridgeScenes.Remove(SceneIdentity);
}

#if WITH_EDITOR
void UActorEntitySubsystem::CancelTransformBridgeRestoration(const TWeakObjectPtr<USceneComponent>& SceneComponent, const TWeakObjectPtr<UActorEntityComponent>& Owner, uint64 Binding)
{
	if (FSuspendedSceneTransformBridges* Bindings = SuspendedSceneTransformBridges.Find(SceneComponent))
	{
		if (const FSuspendedTransformBridgeBinding* Entry = Bindings->Find(Binding); Entry && Entry->Owner.HasSameIndexAndSerialNumber(Owner))
		{
			Bindings->Remove(Binding);
		}
		if (Bindings->IsEmpty())
		{
			SuspendedSceneTransformBridges.Remove(SceneComponent);
		}
	}
	if (FOwnedSuspendedTransformBridges* Bindings = OwnedSuspendedTransformBridges.Find(Owner))
	{
		if (const TWeakObjectPtr<USceneComponent>* Scene = Bindings->Find(Binding); Scene && Scene->HasSameIndexAndSerialNumber(SceneComponent))
		{
			Bindings->Remove(Binding);
		}
		if (Bindings->IsEmpty())
		{
			OwnedSuspendedTransformBridges.Remove(Owner);
		}
	}
}

void UActorEntitySubsystem::OnTransformBridgeObjectTransacted(UObject* Object, const FTransactionObjectEvent& Event)
{
	if (bDeinitializingTransformBridges || !IsInGameThread() || Event.GetEventType() != ETransactionObjectEventType::UndoRedo || !Event.HasPendingKillChange())
	{
		return;
	}
	if (UActorEntityComponent* Owner = Cast<UActorEntityComponent>(Object))
	{
		if (!IsValid(Owner))
		{
			ReleaseTransformBridges(*Owner);
		}
		return;
	}

	USceneComponent* Scene = Cast<USceneComponent>(Object);
	if (!Scene || Scene->HasAnyFlags(RF_BeginDestroyed | RF_FinishDestroyed) || Scene->IsUnreachable())
	{
		return;
	}
	if (!IsValid(Scene))
	{
		// Redo can mark the scene dead without calling DestroyComponent again.
		OnGameThreadComponentDestructionStarted(*Scene);
		return;
	}

	const TWeakObjectPtr<USceneComponent> SceneIdentity(Scene);
	TArray<uint64> Tokens;
	if (const FSuspendedSceneTransformBridges* Bindings = SuspendedSceneTransformBridges.Find(SceneIdentity))
	{
		Bindings->GenerateKeyArray(Tokens);
	}
	for (uint64 Token : Tokens)
	{
		FSuspendedTransformBridgeBinding Binding;
		{
			const FSuspendedSceneTransformBridges* Bindings = SuspendedSceneTransformBridges.Find(SceneIdentity);
			const FSuspendedTransformBridgeBinding* Entry = Bindings ? Bindings->Find(Token) : nullptr;
			if (!Entry)
			{
				continue;
			}
			Binding = *Entry;
		}
		// Consume before callbacks, but leave later tokens indexed so reentrant cleanup can cancel them.
		CancelTransformBridgeRestoration(SceneIdentity, Binding.Owner, Token);
		if (TSharedPtr<FTransformComponentBridge> Bridge = Binding.Bridge.Pin())
		{
			Bridge->RestoreAfterSceneUndo(*this, Binding.Transform, Binding.Owner, SceneIdentity, Token);
		}
	}
}

void UActorEntitySubsystem::PruneTransformBridgeRestorations()
{
	check(IsInGameThread());
	for (auto SceneIt = SuspendedSceneTransformBridges.CreateIterator(); SceneIt; ++SceneIt)
	{
		// Garbage-marked objects can still be restored by undo.
		const bool bSceneGone = SceneIt.Key().IsStale(false, true);
		for (auto BindingIt = SceneIt.Value().CreateIterator(); BindingIt; ++BindingIt)
		{
			const FSuspendedTransformBridgeBinding& Binding = BindingIt.Value();
			if (bSceneGone || Binding.Transform.IsStale(false, true) || Binding.Owner.IsStale(false, true) || !Binding.Bridge.IsValid())
			{
				if (FOwnedSuspendedTransformBridges* OwnedBindings = OwnedSuspendedTransformBridges.Find(Binding.Owner))
				{
					OwnedBindings->Remove(BindingIt.Key());
					if (OwnedBindings->IsEmpty())
					{
						OwnedSuspendedTransformBridges.Remove(Binding.Owner);
					}
				}
				BindingIt.RemoveCurrent();
			}
		}
		if (SceneIt.Value().IsEmpty())
		{
			SceneIt.RemoveCurrent();
		}
	}
}
#endif

TSubclassOf<verse::possessable_component> UActorEntitySubsystem::GetDefaultPossessableComponentClass() const
{
	return verse::possessable_component::StaticClass();
}

void UActorEntitySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.AddUObject(this, &UActorEntitySubsystem::OnCompiledInUObjectsRemoved);
	OnGameThreadComponentDestructionStartedHandle = UE::Engine::OnGameThreadComponentDestructionStarted().AddUObject(this, &UActorEntitySubsystem::OnGameThreadComponentDestructionStarted);
#if WITH_EDITOR
	OnTransformBridgeObjectTransactedHandle = FCoreUObjectDelegates::OnObjectTransacted.AddUObject(this, &UActorEntitySubsystem::OnTransformBridgeObjectTransacted);
	OnTransformBridgePostPurgeHandle = FCoreUObjectDelegates::GetPostPurgeGarbageDelegate().AddUObject(this, &UActorEntitySubsystem::PruneTransformBridgeRestorations);
#endif
}

void UActorEntitySubsystem::Deinitialize()
{
	FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.RemoveAll(this);
	bDeinitializingTransformBridges = true;
#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectTransacted.Remove(OnTransformBridgeObjectTransactedHandle);
	OnTransformBridgeObjectTransactedHandle.Reset();
	FCoreUObjectDelegates::GetPostPurgeGarbageDelegate().Remove(OnTransformBridgePostPurgeHandle);
	OnTransformBridgePostPurgeHandle.Reset();
	SuspendedSceneTransformBridges.Empty();
	OwnedSuspendedTransformBridges.Empty();
#endif
	UE::Engine::OnGameThreadComponentDestructionStarted().Remove(OnGameThreadComponentDestructionStartedHandle);
	OnGameThreadComponentDestructionStartedHandle.Reset();
	BridgeMappingInfo.Empty();
	struct FRetainedTransformBridge
	{
		TWeakObjectPtr<verse::transform_component> Transform;
		TWeakObjectPtr<UActorEntityComponent> Owner;
		TWeakObjectPtr<USceneComponent> SceneComponent;
		uint64 Token;
		TSharedPtr<FTransformComponentBridge> Bridge;
	};
	TArray<FRetainedTransformBridge> RetainedBridges;
	for (const auto& Entry : TransformBridgeBindings)
	{
		for (const FTransformBridgeBinding& Binding : Entry.Value.Bindings)
		{
			if (TSharedPtr<FTransformComponentBridge> Bridge = Binding.Bridge.Pin())
			{
				RetainedBridges.Add({Entry.Key, Binding.Owner, Binding.SceneComponent, Binding.Token, MoveTemp(Bridge)});
			}
		}
		if (verse::transform_component* Transform = Entry.Key.Get())
		{
			Transform->SetPredictsTransformAccessPolicies(Entry.Value.SavedReadPolicy, Entry.Value.SavedWritePolicy);
		}
	}
	TransformBridgeBindings.Empty();
	OwnedTransformBridgeBindings.Empty();
	SceneTransformBridgeBindings.Empty();
	DestroyingTransformBridgeScenes.Empty();
	for (const FRetainedTransformBridge& RetainedBridge : RetainedBridges)
	{
		RetainedBridge.Bridge->UnBindForDestruction(*this, RetainedBridge.Transform, RetainedBridge.Owner, RetainedBridge.SceneComponent, RetainedBridge.Token);
	}

	Super::Deinitialize();
}

void UActorEntitySubsystem::PostInitialize()
{
	Super::PostInitialize();

	RegisterEntityBridgeForObject<FParticleSystemComponentBridge>(this, UFXSystemComponent::StaticClass());
	//RegisterEntityBridgeForObject<FPhysicsComponentBridge>(this, UPrimitiveComponent::StaticClass()); // UE-214406, Enable once again when the physics_component has a purpose again
	RegisterEntityBridgeForObject<FSoundComponentBridge>(this, UAudioComponent::StaticClass());
	RegisterEntityBridgeForObject<FStaticMeshComponentBridge>(this, UStaticMeshComponent::StaticClass());
	RegisterEntityBridgeForObject<FTransformComponentBridge>(this, AActor::StaticClass());
	//RegisterEntityBridgeForObject<FTransformComponentBridge>(this, USceneComponent::StaticClass());
	RegisterEntityBridgeForObject<FTagComponentBridge>(this, AActor::StaticClass());
	RegisterEntityBridgeForObject<FPossessableComponentBridge>(this, APawn::StaticClass(), /*bRegisterOnClients=*/false);
	RegisterEntityBridgeForObject<FLandscapeComponentBridge>(this, ULandscapeHeightfieldCollisionComponent::StaticClass());

	SetupPhysicsQueryConvertor();
}


void UActorEntitySubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	// TODO: Move this to it's own subsystem and make it so that entities aren't reliant on actors.
	// Make sure the persistent SimEntity and LevelEntity exist at this point.
	ALevelEntity::GetOrCreateLevelEntityActor(InWorld.PersistentLevel);
	if (verse::simulation_entity* RootSim = ASimulationEntity::GetRootSimulationEntity(&InWorld))
	{
		ConfigureSimulationEntityForPhysics(RootSim);
	}
}
verse::entity* UActorEntitySubsystem::FindEntityForActor(AActor* Actor, const bool bAllowCreateEntity)
{
	const UActorEntityComponent* InteropComponent = Actor ? Actor->GetComponentByClass<UActorEntityComponent>() : nullptr;

	return InteropComponent ? InteropComponent->GetRootEntity() : nullptr;
}

verse::entity* UActorEntitySubsystem::FindEntityForComponent(const USceneComponent* SceneComponent)
{
	const AActor* Actor = SceneComponent ? SceneComponent->GetOwner() : nullptr;
	const UActorEntityComponent* InteropComponent = Actor ? Actor->GetComponentByClass<UActorEntityComponent>() : nullptr;

	return InteropComponent ? InteropComponent->GetEntityForComponent(SceneComponent) : nullptr;
}

AActor* UActorEntitySubsystem::FindActorForEntity(const verse::entity* Entity) const
{
	AActor* Actor = nullptr;
	USceneComponent* SceneComponent = nullptr;
	FindActorAndComponentForEntity(Entity, Actor, SceneComponent);
	return Actor;
}

void UActorEntitySubsystem::FindActorAndComponentForEntity(const verse::entity* Entity, AActor*& OutActor, USceneComponent*& OutComponent) const
{
	OutActor = nullptr;
	OutComponent = nullptr;
	
	if (!Entity)
	{
		return;
	}

	const TWeakObjectPtr<UActorEntityComponent>* InteropComponentPtr = ActorEntityToComponentMap.Find(Entity);
	if (!InteropComponentPtr)
	{
		// Maybe this is a child entity corresponding with a component. Look for an owning entity which maps the actor.
		if (verse::entity* ParentEntity = Entity->GetParentNative())
		{
			InteropComponentPtr = ActorEntityToComponentMap.Find(ParentEntity);
		}
	}

	const UActorEntityComponent* InteropComponent = InteropComponentPtr ? InteropComponentPtr->Get() : nullptr;
	if (InteropComponent)
	{
		OutActor = InteropComponent->GetOwner();
		OutComponent = InteropComponent->GetComponentForEntity(Entity);
	}
}

const FActorEntityInteropRules* UActorEntitySubsystem::FindInteropRulesForActor(TNotNull<const AActor*> Actor) const
{
	const UClass* ActorClass = Actor->GetClass();
	const UClass* ClosestClass = nullptr;
	const FActorEntityInteropRules* ClosestRule = nullptr;

	for (const FActorEntityInteropRules& ActorEntityRule : GetActorEntityInteropRules())
	{
		const UClass* RuleClass = ActorEntityRule.ActorClass.Get();
		if (RuleClass && ActorClass->IsChildOf(RuleClass))
		{
			if (!ClosestClass || RuleClass->IsChildOf(ClosestClass))
			{
				ClosestClass = RuleClass;
				ClosestRule = &ActorEntityRule;
			}
		}
	}

	if (ClosestRule != nullptr)
	{
		UE_LOGF(LogActorEntitySubsystem, Verbose, "Evaluated FindInteropRulesForActor %ls of class %ls -- ClosestRuleClass = %ls", 
			*Actor->GetActorNameOrLabel(), *ActorClass->GetName(), *ClosestClass->GetName());
	}
	else
	{
		UE_LOGF(LogActorEntitySubsystem, Verbose, "Evaluated FindInteropRulesForActor %ls of class %ls -- No rule found",
			*Actor->GetActorNameOrLabel(), *ActorClass->GetName());
	}

	return ClosestRule;
}

void UActorEntitySubsystem::RegisterActorEntity(verse::entity* Entity, UActorEntityComponent* ActorEntityComponent)
{
	ActorEntityToComponentMap.Add(Entity, ActorEntityComponent);
}

void UActorEntitySubsystem::UnregisterActorEntity(verse::entity* Entity)
{
	ActorEntityToComponentMap.Remove(Entity);
}

void UActorEntitySubsystem::RemoveBridgeMappingsForOwner(const TWeakObjectPtr<const UObject>& Owner)
{
	const int32 NumRemoved = BridgeMappingInfo.RemoveAll([&Owner](const FBridgeMappingInfo& Info) { return Info.Owner.HasSameIndexAndSerialNumber(Owner); });
	if (NumRemoved == 0)
	{
		return;
	}

	TSet<UActorEntityComponent*> ActorEntityComponents;
	for (const TPair<TWeakObjectPtr<verse::entity>, TWeakObjectPtr<UActorEntityComponent>>& EntityAndComponent : ActorEntityToComponentMap)
	{
		if (UActorEntityComponent* ActorEntityComponent = EntityAndComponent.Value.Get())
		{
			ActorEntityComponents.Add(ActorEntityComponent);
		}
	}
	for (UActorEntityComponent* ActorEntityComponent : ActorEntityComponents)
	{
		ActorEntityComponent->RemoveBridgesForOwner(Owner);
	}
}

void UActorEntitySubsystem::UnregisterEntityBridgesForOwner(TNotNull<const UObject*> Owner)
{
	const UObject* OwnerPtr = Owner;
	RemoveBridgeMappingsForOwner(TWeakObjectPtr<const UObject>(OwnerPtr));
}

void UActorEntitySubsystem::OnCompiledInUObjectsRemoved(TConstArrayView<UPackage*> Packages)
{
	TArray<TWeakObjectPtr<const UObject>> Owners;
	for (const FBridgeMappingInfo& Info : BridgeMappingInfo)
	{
		const UClass* OwnerNativeClass = Info.OwnerNativeClass.Get();
		if (OwnerNativeClass && Packages.Contains(OwnerNativeClass->GetOuterUPackage())
			&& !Owners.ContainsByPredicate([&Info](const TWeakObjectPtr<const UObject>& Owner) { return Owner.HasSameIndexAndSerialNumber(Info.Owner); }))
		{
			Owners.Add(Info.Owner);
		}
	}

	for (const TWeakObjectPtr<const UObject>& Owner : Owners)
	{
		RemoveBridgeMappingsForOwner(Owner);
	}
	UE_CLOGF(!Owners.IsEmpty(), LogActorEntitySubsystem, Log, "Removed entity bridge registrations of %d owner(s) whose native package is being unloaded", Owners.Num());
}

void UActorEntitySubsystem::ConfigureSimulationEntityForPhysics(verse::simulation_entity* SimEntity) const
{
	if (ensure(PhysicsQueryConvertor && SimEntity))
	{
		if (verse::physics_scene_component* PhysicsSceneComponent = verse::physics_scene_component::GetForEntity(SimEntity))
		{
			PhysicsSceneComponent->SetQueryConvertor(PhysicsQueryConvertor);
		}
	}
}

Etransform_bridge_origin UActorEntitySubsystem::GetDefaultTransformOrigin(TNotNull<const AActor*> Actor) const
{
	return Etransform_bridge_origin::Center;
}

void UActorEntitySubsystem::OnActorSpawned(AActor* Actor)
{
	if (IsValid(Actor) && !Actor->IsActorBeingDestroyed())
	{
		if (const FActorEntityInteropRules* InteropRules = FindInteropRulesForActor(Actor))
		{
			if (InteropRules->ActorEntityConsidered > EConsideredForActorEntityInterop::No)
			{
				InitInteropForActor(Actor, nullptr, InteropRules->bEnableEntityReplication);
			}
		}
	}
}

void UActorEntitySubsystem::SetupPhysicsQueryConvertor()
{
	if (!IsValid(PhysicsQueryConvertor))
	{
		PhysicsQueryConvertor = NewObject<UPhysicsQueryConvertor>(this);
		PhysicsQueryConvertor->SetActorEntitySubsystem(this);
	}
}

UActorEntityComponent* UActorEntitySubsystem::InitInteropForActor(TNotNull<AActor*> Actor, verse::entity* RootEntity, bool bReplicated, bool bAddToSimulation)
{
	UActorEntityComponent* InteropComponent = Actor->FindComponentByClass<UActorEntityComponent>();
	if (ensure(!InteropComponent))
	{
		InteropComponent = NewObject<UActorEntityComponent>(Actor);
		if (RootEntity)
		{
			InteropComponent->SetRootEntity(RootEntity);
		}
		if (Actor->GetWorld() && Actor->GetWorld()->GetNetMode() != NM_Client)
		{
			InteropComponent->SetIsReplicated(bReplicated);
		}
		Actor->AddInstanceComponent(InteropComponent);
		InteropComponent->RegisterComponent();
		if (bAddToSimulation)
		{
			const FActorEntityInteropRules* InteropRules = FindInteropRulesForActor(Actor);
			const bool bDisableTransformReplication = InteropRules ? (InteropRules->bEnableEntityReplication && InteropRules->bDisableRootEntityTransformReplication) : true;
			InteropComponent->AddEntityToSimulation(bDisableTransformReplication);
		}
	}
	return InteropComponent;
}

const TArray<FActorEntityInteropRules>& UActorEntitySubsystem::GetActorEntityInteropRules() const
{
	static TArray<FActorEntityInteropRules> StaticArray;
	return StaticArray;
}

