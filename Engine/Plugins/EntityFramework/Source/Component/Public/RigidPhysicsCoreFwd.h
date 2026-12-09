// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PhysicsInterfaceDeclaresCore.h"
#include "Templates/SharedPointer.h"
#include "Listenable.h"

//
// UE types used by verse implementation
//
class ICollisionQueryActorConvertor;
class UBodySetup;

struct FCollisionShape;
struct FHitResult;
struct FOverlapResult;

//
// Verse-specific types used by verse implementation
//

namespace verse
{
	//
	// Verse classes
	//
	class collision_box;
	class collision_capsule;
	class collision_element;
	class collision_point;
	class collision_profile;
	class collision_sphere;
	class collision_volume;
	class collision_volume_internal;
	class entity;
	class listenable;
	class mesh_component;
	class physics_scene_component;
	class rigid_body;
	class transform_component;

	struct overlap_hit;
	struct sweep_hit;

	//
	// Native classes
	//
	class FVersePhysicsScene;
	class FVerseRigidBody;

	//
	// Typedefs
	//
	using FVersePhysicsSceneSharedPtr = TSharedPtr<FVersePhysicsScene, ESPMode::ThreadSafe>;
	using FConstVersePhysicsSceneSharedPtr = TSharedPtr<const FVersePhysicsScene, ESPMode::ThreadSafe>;

	using FVerseRigidBodySharedPtr = TSharedPtr<FVerseRigidBody, ESPMode::ThreadSafe>;
	using FConstVerseRigidBodySharedPtr = TSharedPtr<const FVerseRigidBody, ESPMode::ThreadSafe>;

	//
	// Functor typedefs
	//
	using FEntityHitFunctor = TFunction<void(entity*)>;
	using FEntityHitFunctorRef = TFunctionRef<void(entity*)>;
	using FOverlapHitFunctor = TFunction<void(const overlap_hit&)>;
	using FOverlapHitFunctorRef = TFunctionRef<void(const overlap_hit&)>;
	using FSweepHitFunctor = TFunction<void(const sweep_hit&)>;
	using FSweepHitFunctorRef = TFunctionRef<void(const sweep_hit&)>;
}
