// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/Matrix.h"
#include "Math/Transform.h"
#include "Math/Vector.h"

namespace Chaos::Softs
{
	/** Per-component per-frame input buffer for the unified deformable simulation. See the
	 *  InputBuffer doc on FDeformableSimulationProxy for the threading model.
	 *
	 *  Deferred features (carried by the legacy flesh buffer, not currently wired through):
	 *    - Runtime constraint override targets (per-frame FManagedArrayCollection feeding
	 *      FConstraintOverrideTargetFacade).
	 *    - Per-component gravity enable/disable.
	 *    - Per-component runtime body-force multipliers (Stiffness, Damping, Mass,
	 *      Incompressibility, Inflation).
	 *  Re-add the field + populate in FillInputBuffer + consume on the solver side if any
	 *  of these features are requested. */
	struct FUnifiedDeformableInputBuffer
	{
		// Per-deformable curve-driven muscle activation override populated by FillInputBuffer and consumed by FDeformableFleshConstraints::PushMuscleOverride.
		struct FMuscleActivationOverride
		{
			TArray<int32> MuscleIndices;
			TArray<float> MuscleActivation;
		};
		TArray<FMuscleActivationOverride> MuscleActivationPerGroup;  // Indexed by the deformable's solver group id

		// Per-frame component and animation inputs shared by all deformable types.
		float DeltaTime = 0.f;
		int32 LodIndex = INDEX_NONE;
		TArray<FTransform> BoneTransforms;
		TArray<FMatrix44f> RefToLocalMatrices;
		FTransform ComponentTransform = FTransform::Identity;
		float VelocityScale = 0.f;
		FVector3f WorldGravity = FVector3f::ZeroVector;
		FVector3f WindVelocity = FVector3f::ZeroVector;
		bool bIsTeleported = false;
		bool bReset = false;
		bool bResetRestLengthsWithMorphTarget = false;
		FString ResetRestLengthsMorphTargetName;
		// Fixed-step driver (e.g. Dataflow async cache bake) - bypass time-step smoothing.
		bool bFixedTimeStep = false;
	};
}// namespace Chaos::Softs
