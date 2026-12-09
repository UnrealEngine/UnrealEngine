// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Collision/CollisionVolume.h"
#include "CollisionShape.h"
#include "SpatialMath/Transform.h"

#include "SceneGraph.collision_box.gen.ipp"
#include "SceneGraph.collision_capsule.gen.ipp"
#include "SceneGraph.collision_element.gen.ipp"
#include "SceneGraph.collision_point.gen.ipp"
#include "SceneGraph.collision_sphere.gen.ipp"
#include "SceneGraph.collision_volume.gen.ipp"
#include "SceneGraph.collision_volume_internal.gen.ipp"

namespace verse
{
	COLLISION_VOLUME_IMPL();

	collision_volume::collision_volume()
	{
	}

	bool collision_volume::IsCollidable() const
	{
		return CollidableInternal.Get();
	}

	bool collision_volume::IsQueryable() const
	{
		return QueryableInternal.Get();
	}

	void collision_volume::OnCollidableModified()
	{
		// TODO: notify owner
	}

	void collision_volume::OnQueryableModified()
	{
		// TODO: notify owner
	}

	void collision_volume::OnLocalTransformModified()
	{
		// TODO: notify owner
	}

	FTransform3d collision_volume::GetLocalFTransform() const
	{
		return VerseSpatialMath::GetFTransform(LocalTransformInternal.Get());
	}

	FCollisionShape collision_volume::GetFCollisionShape() const
	{
		// TODO: This should be an error
		return FCollisionShape::MakeSphere(50.0);
	}
}

namespace verse
{
	COLLISION_ELEMENT_IMPL();

	collision_profile* collision_element::GetCollisionProfile() const
	{
		return CollisionProfileInternal.Get().IsInitialized()? CollisionProfileInternal.Get().Get() : nullptr;
	}

	void collision_element::OnCollisionProfileModified()
	{
		// TODO: notify owner
	}
}

namespace verse
{
	COLLISION_CAPSULE_IMPL();

	collision_capsule::collision_capsule()
	{
	}

	FCollisionShape collision_capsule::GetFCollisionShape() const
	{
		// Length is the distance between the centers of the end caps. MakeCapsule needs a half
		// height that includes the radius.
		const double Radius = RadiusInternal.Get();
		return FCollisionShape::MakeCapsule(Radius, LengthInternal.Get() * 0.5 + Radius);
	}

	void collision_capsule::OnRadiusModified()
	{
		// TODO: notify owner
	}

	void collision_capsule::OnLengthModified()
	{
		// TODO: notify owner
	}
}

namespace verse
{
	COLLISION_SPHERE_IMPL();

	collision_sphere::collision_sphere()
	{
	}

	FCollisionShape collision_sphere::GetFCollisionShape() const
	{
		return FCollisionShape::MakeSphere(RadiusInternal.Get());
	}

	void collision_sphere::OnRadiusModified()
	{
		// TODO: notify owner
	}
}

namespace verse
{
	COLLISION_POINT_IMPL();

	collision_point::collision_point()
	{
	}

	FCollisionShape collision_point::GetFCollisionShape() const
	{
		return FCollisionShape::MakeSphere(0.0);
	}
}

namespace verse
{
	COLLISION_BOX_IMPL();

	collision_box::collision_box()
	{
	}

	FCollisionShape collision_box::GetFCollisionShape() const
	{
		// Extents are sizes, so the conversion does not negate Left as it does for a position. A negative extent gives
		// the same box as a positive extent.
		return FCollisionShape::MakeBox(VerseSpatialMath::ToScalarFVector(ExtentsInternal.Get()).GetAbs());
	}

	void collision_box::OnExtentsModified()
	{
		// TODO: notify owner
	}
}

namespace verse
{
	COLLISION_VOLUME_INTERNAL_IMPL();
}