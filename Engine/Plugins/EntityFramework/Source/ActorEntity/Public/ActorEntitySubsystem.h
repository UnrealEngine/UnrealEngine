// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "ActorEntityBridge.h"
#include "Engine/World.h"

#include "ActorEntitySubsystem.generated.h"

class AActor;
class FActorEntityBridge;
class UActorEntityComponent;
class ULevel;
class UPhysicsQueryConvertor;
class USceneComponent;

namespace verse
{
	class component;
	class entity;
	class simulation_entity;
}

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

	UPROPERTY()
	TArray<TSoftClassPtr<UObject>> AllowedEntityComponents;
};

USTRUCT()
struct FActorEntityInteropRules
{
	GENERATED_BODY()

	UPROPERTY()
	TSoftClassPtr<AActor> ActorClass = nullptr;

	UPROPERTY()
	EConsideredForActorEntityInterop ActorEntityConsidered = EConsideredForActorEntityInterop::No;

	UPROPERTY()
	TArray<TSoftClassPtr<UObject>> AllowedEntityComponents;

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

	struct FBridgeMappingInfo
	{
		FBridgeMappingInfo() = default;
		FBridgeMappingInfo(TSoftClassPtr<UObject> InActorObjectClass, TSoftClassPtr<verse::component> InEntityComponentClass, TFunction<TSharedRef<FActorEntityBridge>(TNotNull<UObject*>, TNotNull<verse::entity*>)> InFactoryFunction)
			: ActorObjectClass(InActorObjectClass)
			, EntityComponentClass(InEntityComponentClass)
			, FactoryFunction(InFactoryFunction)
		{ }

		TSoftClassPtr<UObject> ActorObjectClass;
		TSoftClassPtr<verse::component> EntityComponentClass;
		TFunction<TSharedRef<FActorEntityBridge>(TNotNull<UObject*>, TNotNull<verse::entity*>)> FactoryFunction;
	};

	const TArray<FBridgeMappingInfo>& GetBridgeMappingInfo() const { return BridgeMappingInfo; }

	template <typename TBridgeType>
	void RegisterEntityBridgeForObject(TSoftClassPtr<UObject> ActorObjectClass, const bool bRegisterOnClients = true)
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
			});
	}
	
protected:
	ACTORENTITY_API void OnActorSpawned(AActor* Actor);
	ACTORENTITY_API virtual UActorEntityComponent* InitInteropForActor(TNotNull<AActor*> Actor, verse::entity* RootEntity = nullptr, bool bReplicated = true, bool bAddToSimulation = true);
	ACTORENTITY_API virtual const TArray<FActorEntityInteropRules>& GetActorEntityInteropRules() const;
	void SetupPhysicsQueryConvertor();

	TArray<FBridgeMappingInfo> BridgeMappingInfo;

	TMap<TWeakObjectPtr<verse::entity>, TWeakObjectPtr<UActorEntityComponent>> ActorEntityToComponentMap;

	FDelegateHandle OnActorSpawnedHandle;

	UPROPERTY()
	TObjectPtr<UPhysicsQueryConvertor> PhysicsQueryConvertor;
};
