// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "SceneGraph.collision_material.gen.h"

#define UE_API COMPONENT_API

namespace Chaos
{
	class FChaosPhysicsMaterial;
}

namespace verse::SceneGraph
{
	UE_API void MakeCollisionMaterial(double StaticFriction, double DynamicFriction, double Restitution, verse::collision_material& OutCollisionMaterial);
}

namespace verse
{
	struct IVerseCollisionMaterial
	{
		virtual ~IVerseCollisionMaterial() = default;

		virtual void InitFromChaosMaterial(const Chaos::FChaosPhysicsMaterial& Material) = 0;
		virtual void WriteToChaosMaterial(Chaos::FChaosPhysicsMaterial& Material) const = 0;
	};

	struct collision_material : public IVerseCollisionMaterial
	{
		COLLISION_MATERIAL_BODY();
		double StaticFriction = 0.5;
		double DynamicFriction = 0.5;
		double Restitution = 0.5;

		collision_material() = default; 
		explicit collision_material(double InStaticFriction, double InDynamicFriction, double InRestitution) : StaticFriction(InStaticFriction), DynamicFriction(InDynamicFriction), Restitution(InRestitution) {}

		UE_API void InitFromChaosMaterial(const Chaos::FChaosPhysicsMaterial& Material) override;
		UE_API void WriteToChaosMaterial(Chaos::FChaosPhysicsMaterial& Material) const override;

		bool operator==(const collision_material& Other) const
		{
			return
				StaticFriction == Other.StaticFriction &&
				DynamicFriction == Other.DynamicFriction &&
				Restitution == Other.Restitution;
		}

		bool operator!=(const collision_material& Other) const
		{
			return !operator==(Other);
		}
	};
}

#undef UE_API