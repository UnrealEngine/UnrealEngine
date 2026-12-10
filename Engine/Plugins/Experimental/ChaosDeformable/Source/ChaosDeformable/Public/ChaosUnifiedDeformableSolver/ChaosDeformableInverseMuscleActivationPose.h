// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivationCore.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"

namespace Chaos
{
	/** External point force (e.g. a weight held in a hand) applied to a bone during FInverseMuscleActivationPoseSolver::Solve. */
	struct FInverseMuscleActivationPointForce
	{
		/** Collection TransformGroup bone the force is attached to. The force loads every joint whose subtree contains this bone. */
		int32 BoneIndex = INDEX_NONE;
		/** Force in the pose space, in the same units as the baked bone mass times gravity (kg cm/s^2 with masses in kg and gravity in cm/s^2). */
		FVector3f Force = FVector3f::ZeroVector;
		/** Application point in the pose space. */
		FVector3f ApplicationPoint = FVector3f::ZeroVector;
	};

	/**
	 * Bone-driven inverse muscle activation solve for a posed skeleton, using the bake data of FInverseMuscleActivationBakeSchema:
	 * skins the streamline points with the baked weights, poses the baked bone centers of mass, sums the bone gravity torque and the
	 * external force torques about the joint pivots, then calls SolveInverseMuscleActivation.
	 * Unlike the in-solver path (simulated vertex positions and masses, solver local space, one frame late), this works directly on the
	 * current pose with rigidly skinned data, so results differ by design whenever the flesh deforms away from its skinned shape.
	 * Keeps its scratch buffers and the last active set (warm start) between calls. Not thread-safe: use one instance per evaluating context.
	 */
	class FInverseMuscleActivationPoseSolver
	{
	public:
		/**
		 * @param Rig                 Rig built with the bake data. Streamline point skinning is required; without bone masses, only the external forces are held.
		 * @param BoneRefToComponent  [Rig.NumBones] rest-to-pose skinning matrix per TransformGroup bone (see ComputePosedBoneCOM).
		 * @param JointPivots         [Rig.NumJoints] posed joint pivots, in the pose space.
		 * @param Gravity             Gravity acceleration in the pose space.
		 * @param ExternalForces      Optional external point forces, in the pose space.
		 * @param Options             Experiment knobs of the core solve (see SolveInverseMuscleActivation).
		 * @param OutDiagnostics      Optional torque breakdown and per fiber state of the core solve.
		 * @return false (activations zeroed) when the rig is invalid, lacks the streamline point skinning, or the inputs are undersized.
		 */
		CHAOSDEFORMABLE_API bool Solve(
			const FInverseMuscleActivationRig& Rig,
			TConstArrayView<FMatrix44f> BoneRefToComponent,
			TConstArrayView<FVector3f> JointPivots,
			const FVector3f& Gravity,
			TConstArrayView<FInverseMuscleActivationPointForce> ExternalForces,
			const FInverseMuscleActivationSolveOptions& Options = FInverseMuscleActivationSolveOptions(),
			FInverseMuscleActivationDiagnostics* OutDiagnostics = nullptr);

		/** Drops the active set kept from the previous Solve, so the next one starts cold. */
		void ResetWarmStart()
		{
			WarmStart = FInverseMuscleActivationWarmStart();
		}

		/** Per-muscle activations of the last Solve, [Rig.NumMuscles]. Not clamped (see SolveInverseMuscleActivation). */
		TConstArrayView<float> GetMuscleActivations() const
		{
			return MuscleActivations;
		}

		/** Skinned streamline points of the last Solve, for debug drawing. */
		TConstArrayView<FVector3f> GetStreamlinePoints() const
		{
			return StreamlinePoints;
		}

		/** Per-joint external torque (gravity plus external forces) of the last Solve. */
		TConstArrayView<FVector3f> GetJointExternalTorques() const
		{
			return JointExternalTorques;
		}

	private:
		TArray<FVector3f> StreamlinePoints;
		TArray<FVector3f> BoneCOM;
		TArray<FVector3f> JointExternalTorques;
		TArray<float> MuscleActivations;
		FInverseMuscleActivationWarmStart WarmStart;
	};
} // namespace Chaos
