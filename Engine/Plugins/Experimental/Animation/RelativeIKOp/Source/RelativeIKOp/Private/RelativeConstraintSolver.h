// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "RelativeConstraintTypes.h"

// Forward declarations
class FPoseOverlay;
struct FRelativeBodyGraphData;
struct FRelativeBodyFrameData;

void ComputePairConstraints(
	TArray<FSolverNodeConstraint>& OutConstraints,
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
