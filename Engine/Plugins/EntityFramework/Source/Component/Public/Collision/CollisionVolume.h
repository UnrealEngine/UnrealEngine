// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "RigidPhysicsCoreFwd.h"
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
		COMPONENT_API collision_volume();

		// Native API
		COMPONENT_API bool IsCollidable() const;
		COMPONENT_API bool IsQueryable() const;
		COMPONENT_API FTransform3d GetLocalFTransform() const;
		COMPONENT_API virtual FCollisionShape GetFCollisionShape() const;

	protected:
		COMPONENT_API void OnCollidableModified();
		COMPONENT_API void OnQueryableModified();
		COMPONENT_API void OnLocalTransformModified();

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
		COMPONENT_API void OnCollisionProfileModified();
		
		// Verse API
		verse::TPtr<TNonNullPtr<verse::collision_profile>> CollisionProfileInternal{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	};

	class collision_capsule : public collision_element
	{
		COLLISION_CAPSULE_DEF();

	public:
		COMPONENT_API collision_capsule();

		// Native API
		COMPONENT_API virtual FCollisionShape GetFCollisionShape() const override;

	protected:
		COMPONENT_API void OnRadiusModified();
		COMPONENT_API void OnLengthModified();

		// Verse API

		// Radius of the end caps, and of the cylindrical section
		TPtr<double> RadiusInternal;
		// Distance between the centers of the end caps
		TPtr<double> LengthInternal;
	};

	class collision_sphere : public collision_element
	{
		COLLISION_SPHERE_DEF();

	public:
		COMPONENT_API collision_sphere();

		// Native API
		COMPONENT_API virtual FCollisionShape GetFCollisionShape() const override;

	protected:
		COMPONENT_API void OnRadiusModified();

		// Verse API
		TPtr<double> RadiusInternal;
	};

	class collision_point : public collision_element
	{
		COLLISION_POINT_DEF();

	public:
		COMPONENT_API collision_point();

		// Native API
		COMPONENT_API virtual FCollisionShape GetFCollisionShape() const override;
	};

	class collision_box : public collision_element
	{
		COLLISION_BOX_DEF();

	public:
		COMPONENT_API collision_box();

		// Native API
		COMPONENT_API virtual FCollisionShape GetFCollisionShape() const override;

	protected:
		COMPONENT_API void OnExtentsModified();

		// Verse API

		// Half the size of the box along each axis
		TPtr<FVVector3> ExtentsInternal;
	};

	class collision_volume_internal : public collision_element
	{
		COLLISION_VOLUME_INTERNAL_DEF();

	public:
	};
}