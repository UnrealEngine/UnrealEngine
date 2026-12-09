// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Chaos/PhysicsObject.h"
#include "Math/Transform.h"

namespace verse
{
class mesh_component;
}

class IPhysicsBodyInstanceOwner;

/**
 * Physics of a mesh_component: puts its bodies in the physics scene, moves them, and applies its collision settings.
 * mesh_component drives its rigid body by default; an asset type whose physics does not fit one rigid body registers
 * its own through mesh_component::RegisterDefaultPhysicsImplementation.
 */
struct FMeshEntityComponentPhysicsImpl
{
	explicit FMeshEntityComponentPhysicsImpl(verse::mesh_component& InOwner)
		: Owner(&InOwner)
	{
	}

	virtual ~FMeshEntityComponentPhysicsImpl() = default;

	/**
	 * Called when the owning component enters the physics scene: it is added to the scene while enabled, or enabled while
	 * in the scene, after its render implementation entered the world. Unlike rendering, not gated by the detail mode.
	 */
	virtual void AddToPhysicsScene(const FTransform& InTransform) = 0;

	/** Called when the owning component is removed from the scene or disabled, before its render implementation leaves the world. Can be called when already out of the physics scene. */
	virtual void RemoveFromPhysicsScene() = 0;

	/** Called once the entity transform changed; UWorldExecutionSubsystem::FlushPhysicsTransforms can run it ahead of a same-frame physics query. */
	virtual void SetTransform(const FTransform& InTransform) = 0;

	/** Called after the owning component's Collidable changed, locally or through replication. */
	virtual void SetIsCollidable(bool bInCollidable) = 0;

	/** Called after the owning component's Queryable changed, locally or through replication. */
	virtual void SetIsQueryable(bool bInQueryable) = 0;

	/** Called on the server after the owning component's CanAffectNavigation changed. */
	virtual void SetCanAffectNavigation(bool bInCanAffectNavigation) = 0;

	/**
	 * Owner of a physics object of this implementation, or nullptr when none of its bodies stands for it. The component returns this
	 * answer as is. PhysicsObject is null when the caller only knows the component, as a client resolving a replicated movement base
	 * does: answer with the owner of a live body standing for the component, else that base never resolves.
	 */
	virtual IPhysicsBodyInstanceOwner* ResolvePhysicsBodyInstanceOwner(Chaos::FConstPhysicsObjectHandle PhysicsObject) = 0;

	/**
	 * Whether this physics can report the entities overlapping the owning component, which EntityEnteredEvent and
	 * EntityExitedEvent are raised from. When it cannot, the component skips that query and warns a listener of the events once.
	 */
	virtual bool SupportsEntityOverlapEvents() const
	{
		return true;
	}

	/**
	 * Whether contacts of this physics reach the owning component, which CollisionEnteredEvent, CollisionEvent and
	 * CollisionExitedEvent are raised from. When they do not, the component warns a listener of the events once.
	 */
	virtual bool SupportsCollisionEvents() const
	{
		return true;
	}

protected:
	// The owning verse mesh_component. Stays valid for the whole lifetime of the implementation because the
	// component owns it through a TUniquePtr and outlives it.
	verse::mesh_component* Owner = nullptr;
};
