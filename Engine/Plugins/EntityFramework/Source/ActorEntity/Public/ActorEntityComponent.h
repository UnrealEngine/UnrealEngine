// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/ActorComponent.h"
#include "Delegates/IDelegateInstance.h"
#include "Net/Serialization/FastArraySerializer.h"

#include "ActorEntityComponent.generated.h"

class ALevelEntity;
class FActorEntityBridge;
class UBaseEntity;
class USceneComponent;

enum ENetMode : int;

namespace verse
{
	class entity;
}

enum class Etransform_bridge_origin : uint8;

UENUM()
enum class EReplicatedTransformBridgeOrigin : uint8
{
	Unset,
	Center,
	Ground,
};

USTRUCT()
struct FActorEntityMappingArrayItem : public FFastArraySerializerItem
{
	GENERATED_BODY()

public:
	FActorEntityMappingArrayItem() = default;
	FActorEntityMappingArrayItem(TNotNull<verse::entity*> InEntity, TNotNull<UObject*> InObject);

	UPROPERTY()
	TObjectPtr<UBaseEntity> Entity;

	UPROPERTY()
	TObjectPtr<UObject> Object;
};

USTRUCT()
struct FActorEntityMappingArray : public FFastArraySerializer
{
	GENERATED_BODY()

public:
	//~ Begin of FFastArraySerializer
	void PostReplicatedAdd(const TArrayView<int32> AddedIndices, int32 FinalSize);
	void PostReplicatedChange(const TArrayView<int32>& ChangedIndices, int32 FinalSize);
	//~ End of FFastArraySerializer

	void Add(TNotNull<verse::entity*> Entity, TNotNull<UObject*> Object);
	void Empty();
	void ReplicatedChangeOrAdd(const TArrayView<int32> Indices);

	bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParms)
	{
		return FFastArraySerializer::FastArrayDeltaSerialize<FActorEntityMappingArrayItem, FActorEntityMappingArray>(Entities, DeltaParms, *this);
	}

	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnReplicatedAdd, TNotNull<verse::entity*>, TNotNull<UObject*>)
	FOnReplicatedAdd OnReplicatedAdd;

private:
	UPROPERTY()
	TArray<FActorEntityMappingArrayItem> Entities;
};

template<>
struct TStructOpsTypeTraits<FActorEntityMappingArray> : public TStructOpsTypeTraitsBase2<FActorEntityMappingArray>
{
	enum
	{
		WithNetDeltaSerializer = true,
	};
};

UCLASS(MinimalAPI)
class UActorEntityComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UActorEntityComponent();

	virtual void BeginDestroy() override;
	virtual void OnComponentCreated() override;
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

#if WITH_EDITOR
	virtual void PostEditUndo() override;
#endif

	ACTORENTITY_API verse::entity* GetRootEntity() const;
	ACTORENTITY_API void SetRootEntity(TNotNull<verse::entity*> Entity);
	
	ACTORENTITY_API void SetActorStateAuthoritative(bool bInIsActorStateAuthoritative);

	/**
	 * Returns true if the actor owns its state (default).
	 * Returns false if the entity owns it, e.g. an interop entity that spawned the actor (see SetActorStateAuthoritative).
	 * This is unrelated to network authority.
	 */
	ACTORENTITY_API bool IsActorStateAuthoritative() const;

	verse::entity* GetEntityForComponent(const USceneComponent* Component) const;

	USceneComponent* GetComponentForEntity(const verse::entity* Entity) const;

	ACTORENTITY_API void AddEntityToSimulation(bool bDisableTransformReplication = true);
	
	ACTORENTITY_API void SetRemoveEntityOnDestruction(bool bInRemoveEntityOnDestruction);

	ACTORENTITY_API TOptional<Etransform_bridge_origin> GetReplicatedDefaultTransformOrigin() const;
	void SetReplicatedDefaultTransformOrigin(Etransform_bridge_origin Origin);
	FSimpleMulticastDelegate OnDefaultTransformOriginChanged;

	void RemoveBridgesForOwner(const TWeakObjectPtr<const UObject>& Owner);
	bool IsDestroyingTransformBridges() const
	{
		return bDestroyingTransformBridges;
	}

private:
	bool bDestroyingTransformBridges = false;
#if WITH_EDITOR
	bool bInComponentDestruction = false;
#endif

	enum class ECreateBridgesBehavior
	{
		All,
		ForAllowedComponents,
		ForExistingComponents,
	};

	TNotNull<verse::entity*> CreateInteropEntity(UObject* Outer, FName Name, bool bEnableEntityReplication) const;
	TNotNull<verse::entity*> InitInteropForRootEntity(TNotNull<AActor*> Actor, TNotNull<UObject*> Outer, bool bEnableEntityReplication, bool bRestrictComponents, const TArray<TSoftClassPtr<UObject>>& AllowedEntityComponents, const TArray<TSoftClassPtr<UObject>>& RestrictedEntityComponents);
	TNotNull<verse::entity*> InitInteropForSubEntity(TNotNull<USceneComponent*> Component, TNotNull<verse::entity*> ParentEntity, bool bEnableEntityReplication, bool bRestrictComponents, const TArray<TSoftClassPtr<UObject>>& AllowedEntityComponents, const TArray<TSoftClassPtr<UObject>>& RestrictedEntityComponents);
	TArray<TSharedRef<FActorEntityBridge>> CreateBridgesForEntity(TNotNull<verse::entity*> Entity, TNotNull<UObject*> Object, ECreateBridgesBehavior CreateBehavior, const TArray<TSoftClassPtr<UObject>>& AllowedEntityComponents, const TArray<TSoftClassPtr<UObject>>& RestrictedEntityComponents, ENetMode LoggingNetMode);

	bool HasAuthority() const;
	void OnEntityReplicatedAdd(TNotNull<verse::entity*> Entity, TNotNull<UObject*> Object);

	UFUNCTION()
	void OnRep_DefaultTransformOrigin();

	// Declared before EntityMappingArray so clients receive them before the root mapping creates and binds the bridges.
	UPROPERTY(Replicated)
	bool bIsActorStateAuthoritative = true;

	UPROPERTY(ReplicatedUsing = OnRep_DefaultTransformOrigin)
	EReplicatedTransformBridgeOrigin DefaultTransformOrigin = EReplicatedTransformBridgeOrigin::Unset;

	UPROPERTY(Replicated)
	bool bRemoveEntityOnDestruction = true;
	
	UPROPERTY(Replicated)
	FActorEntityMappingArray EntityMappingArray;
	
	TArray<TSharedRef<FActorEntityBridge>> ActorEntityBridges;

	TWeakObjectPtr<verse::entity> RootEntity;
	TMap<TWeakObjectPtr<USceneComponent>, TWeakObjectPtr<verse::entity>> ComponentToEntity;
	FDelegateHandle PostRegisterLevelEntityHandle;
};
