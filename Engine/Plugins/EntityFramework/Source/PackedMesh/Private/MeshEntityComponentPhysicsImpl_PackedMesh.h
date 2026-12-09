// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MeshEntityComponentPhysicsImpl.h"

struct FMeshEntityComponentImpl_PackedMesh;

/**
 * Physics of a packed mesh component. The batch bodies live with the packed mesh implementation, which builds them
 * from its batches and reads the component transform and collision settings itself.
 */
struct FMeshEntityComponentPhysicsImpl_PackedMesh final : public FMeshEntityComponentPhysicsImpl
{
	using FMeshEntityComponentPhysicsImpl::FMeshEntityComponentPhysicsImpl;

	// FMeshEntityComponentPhysicsImpl interface
	virtual void AddToPhysicsScene(const FTransform& InTransform) override;
	virtual void RemoveFromPhysicsScene() override;
	virtual void SetTransform(const FTransform& InTransform) override;
	virtual void SetIsCollidable(bool bInCollidable) override;
	virtual void SetIsQueryable(bool bInQueryable) override;
	virtual void SetCanAffectNavigation(bool bInCanAffectNavigation) override;
	virtual IPhysicsBodyInstanceOwner* ResolvePhysicsBodyInstanceOwner(Chaos::FConstPhysicsObjectHandle PhysicsObject) override;

	/**
	 * A packed mesh does not raise its own entered/exited overlap events: reporting what overlaps it would take one overlap
	 * query per shape of every instance, every frame. Another entity's events still report the packed mesh, since its own
	 * query reaches the batch bodies. Supporting them later changes the behavior of published content that already
	 * subscribes, so gate it on the uploaded-at Fortnite version.
	 */
	virtual bool SupportsEntityOverlapEvents() const override
	{
		return false;
	}

	/** The component's collision events are dispatched from its rigid body, and the contacts of the batch bodies do not reach it. */
	virtual bool SupportsCollisionEvents() const override
	{
		return false;
	}

private:
	FMeshEntityComponentImpl_PackedMesh* GetPackedMeshImpl() const;
};
