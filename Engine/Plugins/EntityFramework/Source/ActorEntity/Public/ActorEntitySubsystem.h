// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "ActorEntityBridge.h"
#include "Engine/World.h"
#include "Templates/SubclassOf.h"

#include "ActorEntitySubsystem.generated.h"

class AActor;
class FActorEntityBridge;
class UActorEntityComponent;
class ULevel;
class UPackage;
class UPhysicsQueryConvertor;
class USceneComponent;

namespace verse
{
	class component;
	class entity;
	class possessable_component;
	class simulation_entity;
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

	FDelegateHandle OnActorSpawnedHandle;

	UPROPERTY()
	TObjectPtr<UPhysicsQueryConvertor> PhysicsQueryConvertor;
};
