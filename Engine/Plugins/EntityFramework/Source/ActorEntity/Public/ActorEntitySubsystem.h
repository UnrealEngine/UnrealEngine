// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "ActorEntityBridge.h"
#include "Engine/World.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Templates/SubclassOf.h"

#include "ActorEntitySubsystem.generated.h"

class AActor;
class FActorEntityBridge;
class FTransformComponentBridge;
#if WITH_EDITOR
class FTransactionObjectEvent;
#endif
class UActorComponent;
class UActorEntityComponent;
class ULevel;
class UPackage;
class UPhysicsQueryConvertor;
class USceneComponent;

namespace UE
{
	enum class EPredictsTransformAccessPolicy : uint8;
}

namespace verse
{
	class component;
	class entity;
	class possessable_component;
	class simulation_entity;
	class transform_component;
}

enum class Etransform_bridge_origin : uint8;

UENUM()
enum class EConsideredForActorEntityInterop
{
	No,
	Partial,
	Yes,
};

USTRUCT()
struct FSubEntityInteropRules
{
	GENERATED_BODY()

	UPROPERTY()
	FName ComponentName = NAME_None;

	UPROPERTY()
	EConsideredForActorEntityInterop Considered = EConsideredForActorEntityInterop::No;

	// For Partial: if not empty, only these entity components are created.
	UPROPERTY()
	TArray<TSoftClassPtr<UObject>> AllowedEntityComponents;

	// For Partial: these entity components are never created, even if allowed.
	UPROPERTY()
	TArray<TSoftClassPtr<UObject>> RestrictedEntityComponents;
};

USTRUCT()
struct FActorEntityInteropRules
{
	GENERATED_BODY()

	UPROPERTY()
	TSoftClassPtr<AActor> ActorClass = nullptr;

	UPROPERTY()
	EConsideredForActorEntityInterop ActorEntityConsidered = EConsideredForActorEntityInterop::No;

	// For Partial: if not empty, only these entity components are created.
	UPROPERTY()
	TArray<TSoftClassPtr<UObject>> AllowedEntityComponents;

	// For Partial: these entity components are never created, even if allowed.
	UPROPERTY()
	TArray<TSoftClassPtr<UObject>> RestrictedEntityComponents;

	UPROPERTY()
	EConsideredForActorEntityInterop SubEntitiesConsidered = EConsideredForActorEntityInterop::No;

	UPROPERTY()
	TArray<FSubEntityInteropRules> SubEntityRules;
	
	UPROPERTY()
	bool bEnableEntityReplication = false;

	UPROPERTY()
	bool bDisableRootEntityTransformReplication = true;

	UPROPERTY()
	TArray<FName> ClientActorComponents;

	// Snapshotted per bind; -1 uses the current SceneGraph.Predicts.TransformBridgeRead policy at each access.
	// A shared transform uses the strongest read policy among its bindings.
	UPROPERTY(meta = (ClampMin = "-1", ClampMax = "4"))
	int32 PredictsTransformBridgeReadPolicy = -1;

	// Snapshotted per bind; -1 uses the current SceneGraph.Predicts.TransformBridgeWrite policy at each access.
	// A shared transform uses the strongest write policy among its bindings.
	UPROPERTY(meta = (ClampMin = "-1", ClampMax = "4"))
	int32 PredictsTransformBridgeWritePolicy = -1;
};

UCLASS(Abstract, MinimalAPI)
class UActorEntitySubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	ACTORENTITY_API static UActorEntitySubsystem* Get(const UObject* WorldContextObject);

	ACTORENTITY_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	ACTORENTITY_API virtual void Deinitialize() override;
	ACTORENTITY_API virtual void PostInitialize() override;
	ACTORENTITY_API virtual void OnWorldBeginPlay(UWorld& InWorld) override;

	ACTORENTITY_API virtual verse::entity* FindEntityForActor(AActor* Actor, const bool bAllowCreateEntity = true);
	ACTORENTITY_API verse::entity* FindEntityForComponent(const USceneComponent* SceneComponent);

	ACTORENTITY_API AActor* FindActorForEntity(const verse::entity* Entity) const;
	ACTORENTITY_API void FindActorAndComponentForEntity(const verse::entity* Entity, AActor*& OutActor, USceneComponent*& OutComponent) const;

	// True only while a completed transform bridge binds this exact transform and scene component.
	ACTORENTITY_API bool IsTransformBridgedTo(const verse::transform_component& Transform, const USceneComponent& SceneComponent) const;

	// Game-thread binds exclude phase-one async-loading owners and scenes, whose destruction can run on the loading thread.
	// Each successful bind snapshots its owner's rule; a shared transform uses the strongest remaining contribution.
	ACTORENTITY_API uint64 ClaimTransformBridge(verse::transform_component& Transform, USceneComponent& SceneComponent, UActorEntityComponent& Owner, const TSharedRef<FTransformComponentBridge>& Bridge);
	ACTORENTITY_API bool ReleaseTransformBridge(const TWeakObjectPtr<verse::transform_component>& Transform, const TWeakObjectPtr<UActorEntityComponent>& Owner, uint64 Binding);
	ACTORENTITY_API void ReleaseTransformBridges(const UActorEntityComponent& Owner);
#if WITH_EDITOR
	void CancelTransformBridgeRestoration(const TWeakObjectPtr<USceneComponent>& SceneComponent, const TWeakObjectPtr<UActorEntityComponent>& Owner, uint64 Binding);
#endif

	ACTORENTITY_API const FActorEntityInteropRules* FindInteropRulesForActor(TNotNull<const AActor*> Actor) const;

	ACTORENTITY_API void RegisterActorEntity(verse::entity* Entity, UActorEntityComponent* ActorEntityComponent);
	void UnregisterActorEntity(verse::entity* Entity);


	ACTORENTITY_API void ConfigureSimulationEntityForPhysics(verse::simulation_entity* SimEntity) const;

	/** Origin a transform bridge uses for the actor when neither its entity nor the entity's prefab selects one. Read when the bridge binds. */
	ACTORENTITY_API virtual Etransform_bridge_origin GetDefaultTransformOrigin(TNotNull<const AActor*> Actor) const;

	/** Component created by pawn bridges when their entity has no possessable component. */
	ACTORENTITY_API virtual TSubclassOf<verse::possessable_component> GetDefaultPossessableComponentClass() const;

	struct FBridgeMappingInfo
	{
		FBridgeMappingInfo() = default;
		FBridgeMappingInfo(TSoftClassPtr<UObject> InActorObjectClass, TSoftClassPtr<verse::component> InEntityComponentClass, TFunction<TSharedRef<FActorEntityBridge>(TNotNull<UObject*>, TNotNull<verse::entity*>)> InFactoryFunction, const UObject* InOwner = nullptr)
			: ActorObjectClass(InActorObjectClass)
			, EntityComponentClass(InEntityComponentClass)
			, FactoryFunction(InFactoryFunction)
			, Owner(InOwner)
		{
			const UClass* NativeClass = InOwner ? InOwner->GetClass() : nullptr;
			while (NativeClass && !NativeClass->HasAnyClassFlags(CLASS_Native))
			{
				NativeClass = NativeClass->GetSuperClass();
			}
			OwnerNativeClass = NativeClass;
		}

		TSoftClassPtr<UObject> ActorObjectClass;
		TSoftClassPtr<verse::component> EntityComponentClass;
		TFunction<TSharedRef<FActorEntityBridge>(TNotNull<UObject*>, TNotNull<verse::entity*>)> FactoryFunction;
		TWeakObjectPtr<const UObject> Owner;
		TWeakObjectPtr<const UClass> OwnerNativeClass;
	};

	const TArray<FBridgeMappingInfo>& GetBridgeMappingInfo() const { return BridgeMappingInfo; }

	template <typename TBridgeType>
	UE_DEPRECATED(6.0, "Pass the registering object as Owner. Without it the registration is owned by this subsystem and is not removed when the caller's module unloads.")
	void RegisterEntityBridgeForObject(TSoftClassPtr<UObject> ActorObjectClass, const bool bRegisterOnClients = true)
	{
		RegisterEntityBridgeForObject<TBridgeType>(this, ActorObjectClass, bRegisterOnClients);
	}

	template <typename TBridgeType>
	void RegisterEntityBridgeForObject(TNotNull<const UObject*> Owner, TSoftClassPtr<UObject> ActorObjectClass, const bool bRegisterOnClients = true)
	{
#if WITH_CLIENT_CODE
		if (!bRegisterOnClients && GetWorld() && GetWorld()->IsNetMode(NM_Client))
		{
			return;
		}
#endif
		
		BridgeMappingInfo.Emplace(ActorObjectClass, TBridgeType::GetEntityComponentType().Get(),[](TNotNull<UObject*> InObject, TNotNull<verse::entity*> InEntity)
			{
				TSharedRef<TBridgeType> NewBridge = MakeShared<TBridgeType>();
				NewBridge->Initialize(InObject, InEntity);
				return NewBridge;
			}, Owner);
	}

	ACTORENTITY_API void UnregisterEntityBridgesForOwner(TNotNull<const UObject*> Owner);
	
protected:
	ACTORENTITY_API void OnActorSpawned(AActor* Actor);
	ACTORENTITY_API virtual UActorEntityComponent* InitInteropForActor(TNotNull<AActor*> Actor, verse::entity* RootEntity = nullptr, bool bReplicated = true, bool bAddToSimulation = true);
	ACTORENTITY_API virtual const TArray<FActorEntityInteropRules>& GetActorEntityInteropRules() const;
	void SetupPhysicsQueryConvertor();
	void RemoveBridgeMappingsForOwner(const TWeakObjectPtr<const UObject>& Owner);
	void OnCompiledInUObjectsRemoved(TConstArrayView<UPackage*> Packages);

	TArray<FBridgeMappingInfo> BridgeMappingInfo;

	TMap<TWeakObjectPtr<verse::entity>, TWeakObjectPtr<UActorEntityComponent>> ActorEntityToComponentMap;

private:
	struct FTransformBridgeBinding
	{
		uint64 Token;
		TWeakObjectPtr<UActorEntityComponent> Owner;
		TWeakObjectPtr<USceneComponent> SceneComponent;
		TWeakPtr<FTransformComponentBridge> Bridge;
		int32 ReadPolicy;
		int32 WritePolicy;
	};
	struct FTransformBridgeBindings
	{
		TArray<FTransformBridgeBinding> Bindings;
		UE::EPredictsTransformAccessPolicy SavedReadPolicy{};
		UE::EPredictsTransformAccessPolicy SavedWritePolicy{};
	};
	void UpdateTransformBridgePolicies(const TWeakObjectPtr<verse::transform_component>& Transform, const FTransformBridgeBindings& State);
	TMap<
		TWeakObjectPtr<verse::transform_component>,
		FTransformBridgeBindings,
		FDefaultSetAllocator,
		TWeakObjectPtrMapKeyFuncs<
			TWeakObjectPtr<verse::transform_component>,
			FTransformBridgeBindings>> TransformBridgeBindings;

	using FOwnedTransformBridgeBindings = TMap<uint64, TWeakObjectPtr<verse::transform_component>>;
	// Owner teardown also releases factory-created bridges outside ActorEntityBridges, without scanning other actors' transforms.
	TMap<
		TWeakObjectPtr<UActorEntityComponent>,
		FOwnedTransformBridgeBindings,
		FDefaultSetAllocator,
		TWeakObjectPtrMapKeyFuncs<
			TWeakObjectPtr<UActorEntityComponent>,
			FOwnedTransformBridgeBindings>> OwnedTransformBridgeBindings;
	struct FSceneTransformBridgeBinding
	{
		uint64 Token;
		TWeakObjectPtr<verse::transform_component> Transform;
		TWeakObjectPtr<UActorEntityComponent> Owner;
	};
	void OnGameThreadComponentDestructionStarted(UActorComponent& Component);
	void RemoveSceneTransformBridgeBinding(const TWeakObjectPtr<USceneComponent>& SceneComponent, const TWeakObjectPtr<verse::transform_component>& Transform, const TWeakObjectPtr<UActorEntityComponent>& Owner, uint64 Binding);
	TMap<
		TWeakObjectPtr<USceneComponent>,
		TArray<FSceneTransformBridgeBinding>,
		FDefaultSetAllocator,
		TWeakObjectPtrMapKeyFuncs<
			TWeakObjectPtr<USceneComponent>,
			TArray<FSceneTransformBridgeBinding>>> SceneTransformBridgeBindings;
	TSet<TWeakObjectPtr<USceneComponent>, TWeakObjectPtrSetKeyFuncs<TWeakObjectPtr<USceneComponent>>> DestroyingTransformBridgeScenes;
	FDelegateHandle OnGameThreadComponentDestructionStartedHandle;
#if WITH_EDITOR
	struct FSuspendedTransformBridgeBinding
	{
		TWeakObjectPtr<verse::transform_component> Transform;
		TWeakObjectPtr<UActorEntityComponent> Owner;
		TWeakPtr<FTransformComponentBridge> Bridge;
	};
	using FSuspendedSceneTransformBridges = TMap<uint64, FSuspendedTransformBridgeBinding>;
	using FOwnedSuspendedTransformBridges = TMap<uint64, TWeakObjectPtr<USceneComponent>>;
	void OnTransformBridgeObjectTransacted(UObject* Object, const FTransactionObjectEvent& Event);
	void PruneTransformBridgeRestorations();
	TMap<TWeakObjectPtr<USceneComponent>, FSuspendedSceneTransformBridges, FDefaultSetAllocator,
		TWeakObjectPtrMapKeyFuncs<TWeakObjectPtr<USceneComponent>, FSuspendedSceneTransformBridges>> SuspendedSceneTransformBridges;
	TMap<TWeakObjectPtr<UActorEntityComponent>, FOwnedSuspendedTransformBridges, FDefaultSetAllocator,
		TWeakObjectPtrMapKeyFuncs<TWeakObjectPtr<UActorEntityComponent>, FOwnedSuspendedTransformBridges>> OwnedSuspendedTransformBridges;
	FDelegateHandle OnTransformBridgeObjectTransactedHandle;
	FDelegateHandle OnTransformBridgePostPurgeHandle;
#endif
	uint64 NextTransformBridgeBinding = 0;
	bool bDeinitializingTransformBridges = false;

protected:

	FDelegateHandle OnActorSpawnedHandle;

	UPROPERTY()
	TObjectPtr<UPhysicsQueryConvertor> PhysicsQueryConvertor;
};
