// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UE_CollisionMaterial.h"
#include <limits>
#include "SceneGraph.ue_phys_mat_combine_mode.gen.ipp"
#include "SceneGraph.ue_collision_material.gen.ipp"

namespace verse
{
	void ue_collision_material::InitFromChaosMaterial(const Chaos::FChaosPhysicsMaterial& Material)
	{
		FrictionCombineMode = PhysCombineMode_UEToVerse(Material.FrictionCombineMode);
		RestitutionCombineMode = PhysCombineMode_UEToVerse(Material.RestitutionCombineMode);
		SleepCounterThreshold = Material.SleepCounterThreshold;
		SleepingAngularThreshold = Material.SleepingAngularThreshold;
		SleepingLinearThreshold = Material.SleepingLinearThreshold;
	}

	void ue_collision_material::WriteToChaosMaterial(Chaos::FChaosPhysicsMaterial& Material) const
	{
		Material.FrictionCombineMode = PhysCombineMode_VerseToUE(FrictionCombineMode);
		Material.RestitutionCombineMode = PhysCombineMode_VerseToUE(RestitutionCombineMode);
		Material.SleepCounterThreshold = static_cast<int32>(FMath::Clamp<int64>(SleepCounterThreshold, INT32_MIN, INT32_MAX));
		Material.SleepingAngularThreshold = SleepingAngularThreshold;
		Material.SleepingLinearThreshold = SleepingLinearThreshold;
	}

	Chaos::FChaosPhysicsMaterial::ECombineMode ue_collision_material::PhysCombineMode_VerseToUE(Eue_phys_mat_combine_mode Mode)
	{
		switch (Mode)
		{
		case Eue_phys_mat_combine_mode::EAvg:
			return Chaos::FChaosPhysicsMaterial::ECombineMode::Avg;
		case Eue_phys_mat_combine_mode::EMin:
			return Chaos::FChaosPhysicsMaterial::ECombineMode::Min;
		case Eue_phys_mat_combine_mode::EMultiply:
			return Chaos::FChaosPhysicsMaterial::ECombineMode::Multiply;
		case Eue_phys_mat_combine_mode::EMax:
			return Chaos::FChaosPhysicsMaterial::ECombineMode::Max;
		default:
			checkNoEntry();
		}

		return Chaos::FChaosPhysicsMaterial::ECombineMode();
	}

	Eue_phys_mat_combine_mode ue_collision_material::PhysCombineMode_UEToVerse(Chaos::FChaosPhysicsMaterial::ECombineMode Mode)
	{
		switch (Mode)
		{
		case Chaos::FChaosPhysicsMaterial::ECombineMode::Avg:
			return Eue_phys_mat_combine_mode::EAvg;
		case Chaos::FChaosPhysicsMaterial::ECombineMode::Min:
			return Eue_phys_mat_combine_mode::EMin;
		case Chaos::FChaosPhysicsMaterial::ECombineMode::Multiply:
			return Eue_phys_mat_combine_mode::EMultiply;
		case Chaos::FChaosPhysicsMaterial::ECombineMode::Max:
			return Eue_phys_mat_combine_mode::EMax;
		default:
			checkNoEntry();
		}

		return Eue_phys_mat_combine_mode();
	}
}