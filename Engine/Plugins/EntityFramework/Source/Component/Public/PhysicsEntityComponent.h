// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Physics/EntityComponentChaosData.h"
#include "SpatialMath/Vector3.h"
#include "UpdateConnector.h"

#include "SceneGraph.hit_result.gen.h"
#include "SceneGraph.physics_component.gen.h"

#include "PhysicsEntityComponent.generated.h"

class UPhysicsEntityComponent_Implementation;

namespace verse {

class entity;
class mesh_component;
class transform_component;

struct hit_result
{
	HIT_RESULT_BODY()
	TOptional<TNonNullPtr<entity>> ThisEntity;
	TOptional<TNonNullPtr<component>> ThisComponent;
	TOptional<TNonNullPtr<entity>> OtherEntity;
	TOptional<TNonNullPtr<component>> OtherComponent;
	FVVector3 HitNormal;
	FVVector3 HitLocation;
};

class physics_component : public component
{
	PHYSICS_COMPONENT_DEF();

public:
	COMPONENT_API physics_component();

	// component interface
	COMPONENT_API virtual void OnInitializedInternal() override;
	COMPONENT_API virtual void OnUninitializingInternal() override;
	COMPONENT_API virtual void OnAddedToSceneInternal() override;
	COMPONENT_API virtual void OnRemovingFromSceneInternal() override;

	COMPONENT_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	COMPONENT_API void DispatchPhysicsCollisionHit(const hit_result& HitResult);

	COMPONENT_API void SetWantsImplementation(bool bWants);

	COMPONENT_API ECollisionEnabled::Type GetCollisionEnabled() const;

	COMPONENT_API const FCollisionResponseContainer& GetCollisionResponseToChannels() const;

	COMPONENT_API void Enable();
	COMPONENT_API void Disable();
	COMPONENT_API TOptional<EVerseTrue> IsEnabled();

	DECLARE_MULTICAST_DELEGATE_OneParam(FPhysicsEntityComponentEvent, physics_component&)
	FPhysicsEntityComponentEvent& OnEnabledChanged() { return OnEnabledChangedEvent; }


protected:

	/** Cache pointer of this entity transform component */
	TObjectPtr<transform_component> TransformComponent;

	/** Cache pointer of this entity mesh component */
	TObjectPtr<mesh_component> MeshComponent;

	FEntityComponentChaosData InternalChaosData;

private:

	/**
	 * To support interoperability with actor based content we need to treat components somewhat
	 * like data interfaces where the actual implementation can be abstracted away or optional.
	 */
	friend UPhysicsEntityComponent_Implementation;
	TPtr<bool> bWantsImplementation;
	TPtr<bool> Enabled;
	TSubclassOf<UPhysicsEntityComponent_Implementation> ImplementationClass;
	TObjectPtr<UPhysicsEntityComponent_Implementation> Impl;

	COMPONENT_API void OnRep_Enabled();
	void UpdateImplState();

	FPhysicsEntityComponentEvent OnEnabledChangedEvent;

	TVal<TInterfaceInstance<verse::listenable>> HitEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	//TVal<TOptional<Ecollision_channel_response>> VisibilityChannelResponseOverride;
};

} // verse


UCLASS()
class UPhysicsEntityComponent_Implementation : public UObject
{
	GENERATED_BODY()

public:
	void Initialize();
	void Uninitialize();
	void AddToWorld();
	void RemoveFromWorld();

	ECollisionEnabled::Type GetCollisionEnabled() const;

	const FCollisionResponseContainer& GetCollisionResponseToChannels() const;

private:
	verse::physics_component* GetPhysicsComponent() const;
	FTransform GetTransform() const;
	TNotNull<UWorld*> GetWorldChecked() const;

	/** Create the body instance in the physics engine */
	void InitBodyInstance();
	/** Remove the body instance from the physics engine */
	void TermBodyInstance();

	/**
	 * This method will update this static mesh transform
	 * @param DeltaTime
	 */
	virtual void UpdateBodyInstanceTransform(float DeltaTime);

	UPROPERTY(Transient)
	FBodyInstance BodyInstance;

	FUpdateConnector UpdateBodyInstanceTransformConnector;
};