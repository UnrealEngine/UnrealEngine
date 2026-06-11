// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "RigidPhysicsCore/RigidPhysicsCoreFwd.h"
#include "SpatialMath/Transform.h"

#include "SceneGraph.collision_box.gen.h"
#include "SceneGraph.collision_capsule.gen.h"
#include "SceneGraph.collision_element.gen.h"
#include "SceneGraph.collision_volume_internal.gen.h"
#include "SceneGraph.collision_point.gen.h"
#include "SceneGraph.collision_sphere.gen.h"
#include "SceneGraph.collision_volume.gen.h"


namespace verse
{
	class collision_volume : public UObject
	{
		COLLISION_VOLUME_DEF();

	public:
		RIGIDPHYSICSCORE_API collision_volume();

		// Native API
		RIGIDPHYSICSCORE_API bool IsCollidable() const;
		RIGIDPHYSICSCORE_API bool IsQueryable() const;
		RIGIDPHYSICSCORE_API FTransform3d GetLocalFTransform() const;
		RIGIDPHYSICSCORE_API virtual FCollisionShape GetFCollisionShape() const;

	protected:
		RIGIDPHYSICSCORE_API void OnCollidableModified();
		RIGIDPHYSICSCORE_API void OnQueryableModified();
		RIGIDPHYSICSCORE_API void OnLocalTransformModified();

		// Verse API
		verse::TPtr<bool> CollidableInternal;
		verse::TPtr<bool> QueryableInternal;
		verse::TPtr<FVTransform> LocalTransformInternal;
	};

	class collision_element : public collision_volume
	{
		COLLISION_ELEMENT_DEF();

	public:
		// Native API
		collision_profile* GetCollisionProfile() const;

	protected:
		RIGIDPHYSICSCORE_API void OnCollisionProfileModified();
		
		// Verse API
		verse::TPtr<TNonNullPtr<verse::collision_profile>> CollisionProfileInternal{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	};

	class collision_capsule : public collision_element
	{
		COLLISION_CAPSULE_DEF();

	public:
		RIGIDPHYSICSCORE_API collision_capsule();

		// Native API
		RIGIDPHYSICSCORE_API virtual FCollisionShape GetFCollisionShape() const override;

	protected:
		RIGIDPHYSICSCORE_API void OnRadiusModified();
		RIGIDPHYSICSCORE_API void OnLengthModified();

		// Verse API
		TPtr<double> RadiusInternal;
		TPtr<double> LengthInternal;
	};

	class collision_sphere : public collision_element
	{
		COLLISION_SPHERE_DEF();

	public:
		RIGIDPHYSICSCORE_API collision_sphere();

		// Native API
		RIGIDPHYSICSCORE_API virtual FCollisionShape GetFCollisionShape() const override;

	protected:
		RIGIDPHYSICSCORE_API void OnRadiusModified();

		// Verse API
		TPtr<double> RadiusInternal;
	};

	class collision_point : public collision_element
	{
		COLLISION_POINT_DEF();

	public:
		RIGIDPHYSICSCORE_API collision_point();

		// Native API
		RIGIDPHYSICSCORE_API virtual FCollisionShape GetFCollisionShape() const override;
	};

	class collision_box : public collision_element
	{
		COLLISION_BOX_DEF();

	public:
		RIGIDPHYSICSCORE_API collision_box();

		// Native API
		RIGIDPHYSICSCORE_API virtual FCollisionShape GetFCollisionShape() const override;

	protected:
		RIGIDPHYSICSCORE_API void OnExtentsModified();

		// Verse API
		TPtr<FVVector3> ExtentsInternal;
	};

	class collision_volume_internal : public collision_element
	{
		COLLISION_VOLUME_INTERNAL_DEF();

	public:
	};
}