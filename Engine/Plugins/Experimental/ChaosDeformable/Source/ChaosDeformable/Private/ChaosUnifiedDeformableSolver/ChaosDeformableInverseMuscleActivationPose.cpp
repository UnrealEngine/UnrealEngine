// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivationPose.h"

#include "ChaosUnifiedDeformableSolver/ChaosDeformableInverseMuscleActivationCore.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace Chaos
{
	bool FInverseMuscleActivationPoseSolver::Solve(
		const FInverseMuscleActivationRig& Rig,
		TConstArrayView<FMatrix44f> BoneRefToComponent,
		TConstArrayView<FVector3f> JointPivots,
		const FVector3f& Gravity,
		TConstArrayView<FInverseMuscleActivationPointForce> ExternalForces,
		const FInverseMuscleActivationSolveOptions& Options,
		FInverseMuscleActivationDiagnostics* OutDiagnostics)
	{
		if (!Rig.IsValid() || !Rig.HasStreamlinePointSkinning() || BoneRefToComponent.Num() < Rig.NumBones || JointPivots.Num() < Rig.NumJoints)
		{
			MuscleActivations.Init(0.f, Rig.NumMuscles);
			return false;
		}

		{
			TRACE_CPUPROFILER_EVENT_SCOPE(InverseMuscleActivation_SkinStreamlines);
			SkinStreamlinePoints(Rig, Rig.RestStreamlinePoints, BoneRefToComponent, StreamlinePoints);
		}

		{
			TRACE_CPUPROFILER_EVENT_SCOPE(InverseMuscleActivation_ExternalTorque);
			if (Rig.HasBoneMass())
			{
				ComputePosedBoneCOM(Rig, BoneRefToComponent, BoneCOM);
				ComputeGravityTorqueFromBones(Rig, JointPivots, BoneCOM, Gravity, JointExternalTorques);
			}
			else
			{
				JointExternalTorques.Init(FVector3f::ZeroVector, JointPivots.Num());
			}

			for (const FInverseMuscleActivationPointForce& ExternalForce : ExternalForces)
			{
				AddExternalPointForceTorque(Rig, JointPivots, ExternalForce.BoneIndex, ExternalForce.Force, ExternalForce.ApplicationPoint, JointExternalTorques);
			}
		}

		TRACE_CPUPROFILER_EVENT_SCOPE(InverseMuscleActivation_Solve);
		FInverseMuscleActivationInput Input;
		Input.StreamlinePoints = StreamlinePoints;
		Input.JointPivots = JointPivots;
		Input.JointExternalTorque = JointExternalTorques;
		return SolveInverseMuscleActivation(Rig, Input, MuscleActivations, &WarmStart, Options, OutDiagnostics);
	}
} // namespace Chaos
