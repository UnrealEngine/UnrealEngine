// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SpatialMath/Transform.h"
#include "SceneGraph.origin.gen.h"
#include "SceneGraph.entity_origin.gen.h"
#include "SceneGraph.actor_data.gen.h"
#include "SceneGraph.actor_origin.gen.h"
#include "SceneGraph.socket_origin.gen.h"
#include "UpdateConnector.h"

#include "Origin.generated.h"

class AActor;
enum class ETeleportType : uint8;
enum class EUpdateTransformFlags : int32;

// Struct encapsulating the replicated data for actor origin
USTRUCT()
struct FActorOriginData
{
	GENERATED_BODY()
	
	UPROPERTY()
	TWeakObjectPtr<AActor> WeakActor;
};

namespace verse
{

/**
 * Allows a way to specify an entity as an origin to an other entity
 */
class entity_origin : public UObject
{
	ENTITY_ORIGIN_DEF();

	TVal<TNonNullPtr<entity>> Entity{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TPtr<FVTransform> EntityOriginTransform;

public:
	ENTITY_API virtual void BeginDestroy() override;

	void SetEntityNative(TNonNullPtr<entity> InEntity)
	{
		Entity.Init(InEntity, this);
	}
	
	entity* GetEntityNative() const
	{
		return Entity.Get().IsInitialized() ? (entity*)Entity : nullptr;
	}

	FTransform GetEntityOriginFTransform()
	{
		return VerseSpatialMath::GetFTransform(EntityOriginTransform.Get());
	}

	void SetEntityOriginFTransform(const FTransform& Transform )
	{
		EntityOriginTransform.Set(VerseSpatialMath::CreateFromFTransform(Transform), this);
	}

	/** return the transform changed connector */
	ENTITY_API const FUpdateConnector& GetOriginChangedConnector() const; 

protected:
	ENTITY_API virtual bool IsSupportedForNetworking() const override;
	ENTITY_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	void RegisterOriginChangedConnector() const;
	void UnregisterOriginChangedConnector() const;
	void OnOriginChanged() const;

	ENTITY_API void OnRep_Entity();
	ENTITY_API void OnRep_EntityOriginTransform();
	mutable FUpdateConnector OriginChangedConnector;
};
	
/**
 * Allows a way to specify an actor as an origin to another entity
 */
class actor_origin : public UObject
{
	ACTOR_ORIGIN_DEF();
	
	TVal<FActorOriginData> ActorData;
	TWeakObjectPtr<const AActor> PreviousReplicatedActor = nullptr;
	
protected:
	mutable FUpdateConnector TransformChangedConnector;
	mutable FDelegateHandle TransformChangedDelegateHandle;

	void RegisterTransformChangedConnector() const;
	void UnregisterTransformChangedConnector() const;

	virtual void RegisterTransformChangedDelegate(const AActor* OriginActor) const;
	virtual void UnregisterTransformChangedDelegate(const AActor* OriginActor) const;

	void HandleTransformUpdated(USceneComponent* UpdatedComponent, EUpdateTransformFlags UpdateTransformFlags, ETeleportType Teleport);
	void OnTransformChanged() const;
	
	ENTITY_API virtual void OnRep_ActorData();
	
public:
	ENTITY_API virtual bool IsSupportedForNetworking() const override;
	ENTITY_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	ENTITY_API virtual void BeginDestroy() override;
	
	ENTITY_API void SetActorNative(TNonNullPtr<AActor> InActor);
	ENTITY_API const AActor* GetActorNative() const;

	ENTITY_API void GetTransform(FVTransform& OutTransform) const;
	ENTITY_API virtual FTransform GetTransformNative() const;

	const FUpdateConnector& GetTransformChangedConnector() const;
};

/**
 * Used to set a socket on an actor as the origin for another entity.
 */
class socket_origin : public actor_origin
{
	SOCKET_ORIGIN_DEF();

public:
	virtual FTransform GetTransformNative() const override;

	ENTITY_API void SetSocketNameNative(FString const& InSocketName);

	FString GetSocketNameNative() const;

protected:
	virtual void RegisterTransformChangedDelegate(const AActor* OriginActor) const override;
	virtual void UnregisterTransformChangedDelegate(const AActor* OriginActor) const override;
	
private:
	TPtr<verse::string> SocketName;
};

} // verse

/**
 * Lookup registry for origin types that expose a live transform update connector.
 */
class FOriginConnectorRegistry
{
public:
	using FGetConnectorFn = const FUpdateConnector* (*)(UObject* OriginObject);

	/**
	 * Register a UClass as an origin type that exposes an FUpdateConnector.
	 * Call from StartupModule() of the module that owns the origin class.
	 * @param OriginClass        The UClass of the origin
	 * @param GetFn              Function that downcasts UObject* and returns &GetOriginChangedConnector().
	 * @param DependentTagSeed   Type-unique 32-bit seed used by
	 *                           transform_component::GetDependentInformation() to disambiguate
	 *                           this origin type from others when computing the dependent tag.
	 *                           Pick any constant; each registered type should have its own value
	 *                           so that swapping between two registered origin types reliably
	 *                           triggers a tag transition (which drives preserve-global behavior
	 *                           on reparenting).
	 */
	ENTITY_API static void Register(UClass* OriginClass, FGetConnectorFn GetFn, uint32 DependentTagSeed);

	ENTITY_API static void Unregister(UClass* OriginClass);

	/**
	 * If OriginObject's class was registered, calls the registered function and returns
	 * the connector pointer. Returns nullptr for all unregistered origin types.
	 */
	static const FUpdateConnector* TryGetConnector(UObject* OriginObject);

	/**
	 * Returns the dependent-tag seed supplied at Register() time for OriginObject's class,
	 * or 0 if no matching registration exists.
	 */
	static uint32 GetDependentTagSeed(UObject* OriginObject);

private:
	struct FEntry
	{
		UClass* Class = nullptr;
		FGetConnectorFn GetFn = nullptr;
		uint32 DependentTagSeed = 0;
	};
	static TArray<FEntry>& GetEntries();
};