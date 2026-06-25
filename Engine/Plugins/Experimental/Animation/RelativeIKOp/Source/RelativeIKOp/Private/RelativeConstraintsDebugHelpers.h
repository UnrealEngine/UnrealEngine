// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"

class FPoseOverlay;
class FPrimitiveDrawInterface;
class FRelativeNodeTargetContainer;
struct FNodeTargetFrameData;
struct FRelativeBodyGraphData;
struct FRelativeConstraintSolveResult;
struct FSolverNodeConstraint;

// TODO: Get types into WITH_EDITOR block once arg dependencies are fixed
// Component-space vert positions for one constraint pair — used for both source and target sides.
struct FDebugConstraintVerts
{
	FVector PosA_A = FVector::ZeroVector;
	FVector PosB_B = FVector::ZeroVector;
	double Weight = 0.0;
	bool bFullPos = false;
	FVector PosA_B = FVector::ZeroVector;
	FVector PosB_A = FVector::ZeroVector;
};

// Retarget range and feasibility bounds for one edge-node
struct FDebugConstraintSpace
{
	FVector RangeStart = FVector::ZeroVector;
	FVector RangeEnd = FVector::ZeroVector;
	double TargetAlpha = 0.0;
	FDoubleInterval FeasibleRange = {0.0, 1.0};
};

// One edge's contribution toward a target's solved position.
struct FDebugEdgeContribution
{
	// Edge contribution offset from solve position
	FVector Offset = FVector::ZeroVector;
	// Target-normalized edge weight
	double RelativeWeight = 0.0;
};

// Solver output for one target node
struct FDebugTargetSolveResult
{
	// Final (or post-solve) target position
	FVector TargetPosition = FVector::ZeroVector;
	// Target blend weight
	double BlendWeight = 1.0;
	// Constraint contributions
	TArray<FDebugEdgeContribution> Contributions;
};

#if WITH_EDITOR

// Fill edge constraint debug vis data structures from extra debug fields in constraints
void BuildConstraintDebugInfo(
	TArray<FDebugConstraintVerts>& OutSourceConstraintVerts,
	TArray<FDebugConstraintVerts>& OutTargetConstraintVerts,
	const TArray<FSolverNodeConstraint>& FrameConstraints,
	const FRelativeBodyGraphData& GraphData,
	const TArray<FNodeTargetFrameData>& NodeFrameData,
	const TArray<FTransform>& SourcePose,
	const FPoseOverlay& TargetPose,
	const TArray<FName>& FullRetargetBones);

// Fill constraint pair space (feasibility) info
void BuildSolverPairSpaceDebugInfo(
	TArray<FDebugConstraintSpace>& OutConstraintSpaces,
	const TArray<FSolverNodeConstraint>& FrameConstraints,
	const FRelativeBodyGraphData& GraphData,
	const TArray<FNodeTargetFrameData>& NodeFrameData,
	const FPoseOverlay& TargetPose);

// Fill target solve debug vis data from solver data
void BuildSolverGoalDebugInfo(
	TArray<FDebugTargetSolveResult>& OutDebugSolveResults,
	const TArray<FRelativeConstraintSolveResult>& SolveResults,
	const TArray<FSolverNodeConstraint>& FrameConstraints,
	const FRelativeNodeTargetContainer& TargetContainer,
	const TArray<FNodeTargetFrameData>& NodeFrameData,
	const FPoseOverlay& TargetPose);

// Draw constraint pair verts (source or target side)
void DrawConstraintVerts(
	FPrimitiveDrawInterface* PDI,
	const FTransform& BaseTransform,
	double Scale,
	const TArray<FDebugConstraintVerts>& PairVerts);

// Draw constraint retarget range and feasibility bounds
void DrawConstraintSpaces(
	FPrimitiveDrawInterface* PDI,
	const FTransform& BaseTransform,
	double Scale,
	const TArray<FDebugConstraintSpace>& PairSpaces);

// Draw solver goal positions with per-edge contributions
void DrawSolverGoals(
	FPrimitiveDrawInterface* PDI,
	const FTransform& BaseTransform,
	double Scale,
	const TArray<FDebugTargetSolveResult>& DebugSolveResults);

#endif // WITH_EDITOR
