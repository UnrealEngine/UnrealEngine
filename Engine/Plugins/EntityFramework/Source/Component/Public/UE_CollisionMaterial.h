// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Chaos/Defines.h"
#include "Collision/CollisionMaterial.h"
#include "SceneGraph.ue_phys_mat_combine_mode.gen.h"
#include "SceneGraph.ue_collision_material.gen.h"

#define UE_API COMPONENT_API

namespace verse
{
	class mesh_part;

	struct ue_collision_material : public IVerseCollisionMaterial
	{
		UE_COLLISION_MATERIAL_BODY();

		ue_collision_material() = default; // See HasUEPhysicsProperties.native.verse for default values
		explicit ue_collision_material(Eue_phys_mat_combine_mode InFrictionCombineMode, Eue_phys_mat_combine_mode InRestitutionCombineMode, int64 InSleepCounterThreshold, double InSleepingAngularThreshold, double InSleepingLinearThreshold) :
			FrictionCombineMode(InFrictionCombineMode),
			RestitutionCombineMode(InRestitutionCombineMode),
			SleepCounterThreshold(InSleepCounterThreshold),
			SleepingAngularThreshold(InSleepingAngularThreshold),
			SleepingLinearThreshold(InSleepingLinearThreshold)
		{}

		UE_API void InitFromChaosMaterial(const Chaos::FChaosPhysicsMaterial& Material) override;
		UE_API void WriteToChaosMaterial(Chaos::FChaosPhysicsMaterial& Material) const override;
		UE_API static Chaos::FChaosPhysicsMaterial::ECombineMode PhysCombineMode_VerseToUE(Eue_phys_mat_combine_mode Mode);
		UE_API static Eue_phys_mat_combine_mode PhysCombineMode_UEToVerse(Chaos::FChaosPhysicsMaterial::ECombineMode Mode);

		// Verse API
		// NOTE: These values are set by collision_material.
		double StaticFriction = 0.5;
		double DynamicFriction = 0.5;
		double Restitution = 0.5;
		// END NOTE
		Eue_phys_mat_combine_mode FrictionCombineMode = Eue_phys_mat_combine_mode::EAvg;
		Eue_phys_mat_combine_mode RestitutionCombineMode = Eue_phys_mat_combine_mode::EAvg;
		int64 SleepCounterThreshold = 0;
		double SleepingAngularThreshold = 1.0;
		double SleepingLinearThreshold = 1.0;
	};
}

#undef UE_API