// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/EngineTypes.h"
#include "Math/Transform.h"
#include "RigidPhysicsCoreFwd.h"

class IPhysicsBodyInstanceOwner;
class UBodySetup;
class UObject;
struct FBodyInstance;
struct FCollisionResponseContainer;
struct FMassPhysicsCollisionSettingsFragment;

#define UE_API COMPONENT_API

/**
 * The body of a mesh, as verse::FVerseRigidBody sets it up and creates it for the mesh component of a loaded entity. Shared with
 * what collides a mesh whose entity is not loaded (the entity metadata proxies), so both go through the same code: the body's settings
 * come from the mesh asset's body setup, and its collision mode from the mesh component's Collidable and Queryable (verse::MakeCollisionEnabled).
 */
namespace UE::SceneGraphPhysics
{
	/**
	 * Gives the body what every mesh body starts from: the collision profile, or the responses and object type, the mesh editor stored on
	 * the body setup's default instance; mass from all shapes; collision notifications. Before the body is created.
	 */
	UE_API void ConfigureMeshBodyInstance(FBodyInstance& BodyInstance, const UBodySetup* BodySetup);

	/**
	 * Creates the configured body in the physics scene, with the shapes of the body setup. A zero scale, which physics does not
	 * support, is replaced by a very small one. SourceObject and BodyInstanceOwner are what hits on the body resolve to; both can be null.
	 */
	UE_API void InitMeshBodyInstance(FBodyInstance& BodyInstance, UBodySetup& BodySetup, const FTransform& Transform, UObject* SourceObject,
		FPhysScene& PhysicsScene, IPhysicsBodyInstanceOwner* BodyInstanceOwner);

	/**
	 * Fills the collision settings a mesh body publishes on its Mass entity, which navigation relevance reads: what the body responds
	 * to, its collision mode, and whether it can affect navigation.
	 */
	UE_API void BuildMeshCollisionSettingsFragment(const FCollisionResponseContainer& CollisionResponse, ECollisionEnabled::Type CollisionEnabled, bool bCanAffectNavigation,
		FMassPhysicsCollisionSettingsFragment& OutFragment);
} // UE::SceneGraphPhysics

#undef UE_API
