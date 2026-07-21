// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Component.h"
#include "Engine/EngineTypes.h"
#include "Collision/CollisionQuery.h"
#include "RigidPhysicsCoreFwd.h"
#include "SpatialMath/Transform.h"
#include "SpatialMath/Vector3.h"

#include "SceneGraph.physics_scene_component.gen.h"

class UEntityRegistry;

namespace verse
{
	class FVersePhysicsScene;

	// TODO: This should be a System rather than a component (though
	// we may wrap the system in a component again later when we want
	// to support multiple physics scenes per simulation)
	//
	// TODO: physics_scene_component should be in the RigidPhysics module
	// but mesh_component depends on it (and the entity extension methods
	// in PhysicsSceneComponent.native.verse) to register its collision
	// as a static collider.
	//
	class physics_scene_component : public verse::component
	{
		PHYSICS_SCENE_COMPONENT_DEF();

		static COMPONENT_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

		friend UEntityRegistry;

	public:
		// Get the physics_scene_component for the specified entity
		static COMPONENT_API physics_scene_component* GetForEntity(TNotNull<entity*> InEntity);

		COMPONENT_API physics_scene_component();
		COMPONENT_API ~physics_scene_component();

		COMPONENT_API void FindShapeOverlaps(TNonNullPtr<verse::collision_volume> QueryShape, FVTransform const& QueryTransform, TArray<verse::overlap_hit>&) const;
		COMPONENT_API void FindShapeSweepHits(TNonNullPtr<verse::collision_volume> QueryShape, FVTransform const& QueryTransform, FVVector3 const& QueryTraceVector, TArray<verse::sweep_hit>&) const;
		COMPONENT_API void FindShapeSweepHitsPredicts(TNonNullPtr<verse::collision_volume> QueryShape, FVTransform const& QueryTransform, FVVector3 const& QueryTraceVector, TArray<verse::sweep_hit>&) const;
		COMPONENT_API void FindEntityOverlaps(TNonNullPtr<verse::entity> QueryEntity, FVTransform const& QueryTransform, TArray<verse::overlap_hit>&) const;
		COMPONENT_API void FindEntitySweepHits(TNonNullPtr<verse::entity> QueryEntity, FVTransform const& QueryTransform, FVVector3 const& QueryTraceVector, TArray<verse::sweep_hit>&) const;

		// component interface
		COMPONENT_API virtual void OnInitializedInternal() override;
		COMPONENT_API virtual void OnUninitializingInternal() override;
		COMPONENT_API virtual void OnAddedToSceneInternal() override;
		COMPONENT_API virtual void OnRemovingFromSceneInternal() override;

		// For internal use by other native components
		FVersePhysicsScene* GetPhysicsScene()
		{
			return PhysicsScene.Get();
		}

		// The query convertor will get set for worlds that have contain actors and bridges
		// to convert query results from actors to entities.
		COMPONENT_API ICollisionQueryActorConvertor* GetQueryConvertor();
		COMPONENT_API void SetQueryConvertor(const TScriptInterface<ICollisionQueryActorConvertor>& InQueryConvertorOwner);

		// Builds the verse::collision_element describing which sub-volume of a hit component was struck.
		// A default UMeshPartCollisionElementBuilder is installed in OnAddedToSceneInternal if nothing has been set
		// externally, so mesh_part injection works even when no actor<->entity bridge is present.
		COMPONENT_API ICollisionElementBuilder* GetCollisionElementBuilder();
		COMPONENT_API void SetCollisionElementBuilder(const TScriptInterface<ICollisionElementBuilder>& InCollisionElementBuilder);

	protected:
#if WITH_EDITOR
		COMPONENT_API virtual void OnTearDownForReInstantiation(TNotNull<UWorld*> InWorld) override final;
#endif

	private:
		FVersePhysicsSceneSharedPtr PhysicsScene;
		TScriptInterface<ICollisionQueryActorConvertor> QueryConvertor;
		TScriptInterface<ICollisionElementBuilder> CollisionElementBuilder;
	};
}
