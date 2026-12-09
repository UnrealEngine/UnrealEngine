// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "RelativeConstraintTypes.h"

// Forward declarations
class FPoseOverlay;
struct FRelativeBodyGraphData;
struct FRelativeBodyFrameData;

FTransform BuildFloorTransform(
	const FQuat& Rotation,
	const FVector& Translation,
	double SourceScale = 1.0);

bool VerifyFloorConstraint(const FQuat& FloorNormal);

void ComputePairConstraints(
	TArray<FSolverNodeConstraint>& OutConstraints,
	TArray<FNodeFloorResult>& OutNodeFloorResults,
	const FRelativeConstraintsContext& SolverContext,
	const FRelativeConstraintComputeParams& ConstraintParams,
	double SourceScale);

void AmplifyConstraintWeights(
	  TArray<FSolverNodeConstraint>& UpdateConstraints,
	  const FRelativeConstraintsContext& SolverContext,
	  const FRelativeConstraintAmplifyParams& AmplifyParams);

void SolveConstraints(
	  TArray<FRelativeConstraintSolveResult>& SolveDeltas,
	  const TArray<FSolverNodeConstraint>& Constraints,
	  const FRelativeConstraintsContext& SolverContext,
	  const TArray<FVector>& Velocity,
	  const FRelativeConstraintSolverParams& SolveParams,
	  bool bSolveAttachScale,
	  bool bApplyDamping);

// Apply solved deltas to the target pose overlay (blends each target from its goal/FK
// fallback toward the constraint-satisfying position by BlendWeight). Writes SolverContext.TargetPose.
void ApplyConstraintDeltas(
	  FRelativeConstraintsContext& SolverContext,
	  const TArray<FRelativeConstraintSolveResult>& SolveDeltas,
	  const TArray<FVector>& TargetOriginLocs);

// Update per-node delta history (source velocity + accumulated pos/scale deltas) for next frame.
// Writes SolverContext.DeltaData.
void UpdateConstraintNodeDeltas(
	  FRelativeConstraintsContext& SolverContext,
	  const TArray<FRelativeConstraintSolveResult>& SolveDeltas,
	  const TArray<FVector>& IntersectDeltas,
	  const TArray<FNodeFloorResult>& NodeFloorResults,
	  const double InvSourceScale,
	  const double bSolveWithPushOutDamping);
