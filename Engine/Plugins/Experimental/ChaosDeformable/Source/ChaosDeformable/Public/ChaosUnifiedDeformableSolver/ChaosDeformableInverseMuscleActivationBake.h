// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

struct FManagedArrayCollection;

namespace Chaos
{
	/** Settings of BakeInverseMuscleActivation. */
	struct FInverseMuscleActivationBakeSettings
	{
		/** Maximum number of bone influences kept per streamline point (the strongest ones, renormalized to sum to 1). */
		int32 MaxBoneInfluences = 4;
	};

	/** Outcome of BakeInverseMuscleActivation. */
	struct FInverseMuscleActivationBakeResult
	{
		bool bBakedStreamlinePointSkinning = false;
		bool bBakedBoneMass = false;
		int32 NumStreamlinePoints = 0;
		/** Streamline points that received no bone influence. They keep their rest position when skinned. */
		int32 NumUnskinnedStreamlinePoints = 0;
		/** Non-kinematic "Mass" attributed to bones (the mass the anim path holds against gravity). */
		double TotalDynamicMass = 0.0;
		/** Non-kinematic mass on vertices without bone weights. It is not attributed to any bone, matching the in-solver gravity term. */
		double UnassignedDynamicMass = 0.0;
		/** Problems found while baking (missing data, empty or duplicate curve names), for the caller to surface. */
		TArray<FString> Warnings;
	};

	/**
	 * Writes the FInverseMuscleActivationBakeSchema data onto a flesh rest collection so the inverse muscle activation can run from bones only
	 * (FInverseMuscleActivationRig::BuildFromCollection reads it back):
	 * - Per streamline point bone indices/weights: the FVertexBoneWeightsFacade weights of the parent tetrahedron vertices of the
	 *   "MuscleStreamlines" tetrahedral bindings, blended with the barycentric weights, truncated to the strongest Settings.MaxBoneInfluences
	 *   and renormalized to sum to 1.
	 * - Per TransformGroup bone mass and rest center of mass: the Vertices "Mass" attribute summed per vertex dominant bone. Kinematic
	 *   vertices and zero-mass vertices are excluded, as FDeformableSimulationFlesh does when it builds particle masses.
	 * Data that cannot be baked is removed from the collection (rather than left stale) and reported in OutResult.Warnings.
	 * Also validates MuscleActivationCurveName (see ValidateMuscleActivationCurveNames).
	 * Returns true when both the streamline point skinning and the bone masses were baked.
	 */
	CHAOSDEFORMABLE_API bool BakeInverseMuscleActivation(
		FManagedArrayCollection& Collection,
		const FInverseMuscleActivationBakeSettings& Settings,
		FInverseMuscleActivationBakeResult& OutResult);

	/**
	 * Appends a warning per muscle with an empty MuscleActivationCurveName (its activation cannot be written as an animation curve)
	 * and per curve name shared by several muscles (they would overwrite each other's curve).
	 */
	void ValidateMuscleActivationCurveNames(const FManagedArrayCollection& Collection, TArray<FString>& OutWarnings);
} // namespace Chaos
