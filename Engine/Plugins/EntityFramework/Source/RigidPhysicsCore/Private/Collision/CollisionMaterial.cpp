// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigidPhysicsCore/Collision/CollisionMaterial.h"
#include "Chaos/Defines.h"

#include "SceneGraph.collision_material.gen.ipp"

namespace verse::SceneGraph
{
	void MakeCollisionMaterial(double StaticFriction, double DynamicFriction, double Restitution, verse::collision_material& OutCollisionMaterial)
	{
		OutCollisionMaterial.StaticFriction = StaticFriction;
		OutCollisionMaterial.DynamicFriction = DynamicFriction;
		OutCollisionMaterial.Restitution = Restitution;
	}
}

namespace verse
{
	void collision_material::InitFromChaosMaterial(const Chaos::FChaosPhysicsMaterial& Material)
	{
		StaticFriction = Material.StaticFriction;
		DynamicFriction = Material.Friction;
		Restitution = Material.Restitution;
	}

	void collision_material::WriteToChaosMaterial(Chaos::FChaosPhysicsMaterial& Material) const
	{
		Material.StaticFriction = StaticFriction;
		Material.Friction = DynamicFriction;
		Material.Restitution = Restitution;
	}
}