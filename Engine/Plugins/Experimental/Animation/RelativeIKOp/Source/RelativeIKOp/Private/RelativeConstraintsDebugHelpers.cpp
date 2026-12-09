// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RelativeConstraintsDebugHelpers.h"

#if WITH_EDITOR

#include "IKRigDebugRendering.h"
#include "PoseOverlay.h"
#include "PrimitiveDrawingUtils.h"
#include "RelativeBodyAnimAttributes.h"
#include "RelativeConstraintTypes.h"
#include "Engine/EngineTypes.h"
#include "RelativeConstraintSolver.h"

void BuildConstraintDebugInfo(
	TArray<FDebugConstraintVerts>& OutSourceConstraintVerts,
	TArray<FDebugConstraintVerts>& OutTargetConstraintVerts,
	const TArray<FSolverNodeConstraint>& FrameConstraints,
	const FRelativeNodeTargetContainer& TargetContainer,
	const FRelativeBodyGraphData& GraphData,
	const TArray<FNodeTargetFrameData>& NodeFrameData,
	const TArray<FTransform>& SourcePose,
	const FPoseOverlay& TargetPose,
	const TArray<FName>& FullRetargetBones,
	const FTransform SourceFloorTfm,
	const FTransform TargetFloorTfm,
	bool bBakedData)
{
	// NOTE: Only (enabled) active edges have constraint data, so "show all pairs" only covers those
	OutSourceConstraintVerts.Reset(TargetContainer.NumActiveEdges());
	OutTargetConstraintVerts.Reset(TargetContainer.NumActiveEdges());

	for (int32 ActiveEdgeIdx : TargetContainer.GetActiveEdges())
	{
		const int32 EdgeIdx = TargetContainer.GetEdgeIdx(ActiveEdgeIdx);
		const int32 NodeIdxA = GraphData.EdgeNodes[2*EdgeIdx+0].NodeIndex;
		const int32 NodeIdxB = GraphData.EdgeNodes[2*EdgeIdx+1].NodeIndex;

		const FSolverNodeConstraint& ConstraintA = FrameConstraints[2*ActiveEdgeIdx+0];
		const FSolverNodeConstraint& ConstraintB = FrameConstraints[2*ActiveEdgeIdx+1];

		FDebugConstraintVerts& SrcVerts = OutSourceConstraintVerts.AddDefaulted_GetRef();
		FDebugConstraintVerts& TgtVerts = OutTargetConstraintVerts.AddDefaulted_GetRef();

		const int32 SrcBoneIdxA = NodeFrameData[NodeIdxA].SourceSkelIndex;
		const int32 SrcBoneIdxB = NodeFrameData[NodeIdxB].SourceSkelIndex;
		const int32 TgtBoneIdxA = NodeFrameData[NodeIdxA].TargetSkelIndex;
		const int32 TgtBoneIdxB = NodeFrameData[NodeIdxB].TargetSkelIndex;
		
		const FTransform UseSourceFloorTfm = (bBakedData) ? FTransform::Identity : SourceFloorTfm; 

		const FTransform SrcTfmA = SourcePose.IsValidIndex(SrcBoneIdxA) ? SourcePose[SrcBoneIdxA] : FTransform::Identity;
		const FTransform SrcTfmB = SourcePose.IsValidIndex(SrcBoneIdxB) ? SourcePose[SrcBoneIdxB] : UseSourceFloorTfm;
		
		const FTransform TgtTfmA = TargetPose.IsValidIndex(TgtBoneIdxA) ? TargetPose[TgtBoneIdxA] : FTransform::Identity;
		const FTransform TgtTfmB = TargetPose.IsValidIndex(TgtBoneIdxB) ? TargetPose[TgtBoneIdxB] : TargetFloorTfm;

		const bool bNormal = (GraphData.Edges[EdgeIdx].ConstraintType == ERelativeBodyNodeConstraintType::Normal);
		const bool bFullA = FullRetargetBones.Contains(GraphData.Nodes[NodeIdxA].BoneName);
		const bool bFullB = FullRetargetBones.Contains(GraphData.Nodes[NodeIdxB].BoneName);
		const bool bFullPos = !bNormal && (bFullA || bFullB);

		SrcVerts.PosA_A = SrcTfmA.TransformPosition(ConstraintA.DbgSourcePosA_A);
		SrcVerts.PosB_B = SrcTfmB.TransformPosition(ConstraintB.DbgSourcePosA_A);
		SrcVerts.Weight = ConstraintA.DbgBaseWeight;
		SrcVerts.bBaked = bBakedData;

		TgtVerts.PosA_A = TgtTfmA.TransformPosition(ConstraintA.DbgTargetPosA_A);
		TgtVerts.PosB_B = TgtTfmB.TransformPosition(ConstraintB.DbgTargetPosA_A);
		TgtVerts.Weight = ConstraintA.DbgBaseWeight;
		TgtVerts.bBaked = bBakedData;
		
		TgtVerts.bFullPos = bFullPos;
		if (bFullPos)
		{
			// DbgTargetPosB_A: B in A's bone-local for ConstraintA, A in B's bone-local for ConstraintB
			TgtVerts.PosB_A = TgtTfmA.TransformPosition(ConstraintA.DbgTargetPosB_A);
			TgtVerts.PosA_B = TgtTfmB.TransformPosition(ConstraintB.DbgTargetPosB_A);
		}
	}
}

void BuildSolverPairSpaceDebugInfo(
	TArray<FDebugConstraintSpace>& OutConstraintSpaces,
	const TArray<FSolverNodeConstraint>& FrameConstraints,
	const FRelativeNodeTargetContainer& TargetContainer,
	const FRelativeBodyGraphData& GraphData,
	const TArray<FNodeTargetFrameData>& NodeFrameData,
	const FPoseOverlay& TargetPose)
{
	// Compact, same layout as the constraints (disabled edges are left as degenerate spaces, which the draw skips)
	OutConstraintSpaces.Init({}, 2*TargetContainer.NumActiveEdges());

	for (int32 ActiveEdgeIdx : TargetContainer.GetActiveEdges())
	{
		const int32 EdgeIdx = TargetContainer.GetEdgeIdx(ActiveEdgeIdx);
		const int32 NodeIdxA = GraphData.EdgeNodes[2*EdgeIdx+0].NodeIndex;
		const int32 NodeIdxB = GraphData.EdgeNodes[2*EdgeIdx+1].NodeIndex;

		const FSolverNodeConstraint& ConstraintA = FrameConstraints[2*ActiveEdgeIdx+0];
		const FSolverNodeConstraint& ConstraintB = FrameConstraints[2*ActiveEdgeIdx+1];

		if (FMath::IsNearlyZero(ConstraintA.DbgBaseWeight))
		{
			continue;
		}
		
		const int32 TgtBoneIdxA = NodeFrameData[NodeIdxA].TargetSkelIndex;
		const int32 TgtBoneIdxB = NodeFrameData[NodeIdxB].TargetSkelIndex;
		
		const FTransform TgtTfmA = TargetPose.IsValidIndex(TgtBoneIdxA) ? TargetPose[TgtBoneIdxA] : FTransform::Identity;
		const FTransform TgtTfmB = TargetPose.IsValidIndex(TgtBoneIdxB) ? TargetPose[TgtBoneIdxB] : FTransform::Identity;
		
		FDebugConstraintSpace& SpaceA = OutConstraintSpaces[2*ActiveEdgeIdx+0];
		FDebugConstraintSpace& SpaceB = OutConstraintSpaces[2*ActiveEdgeIdx+1];
		
		SpaceA.RangeStart = TgtTfmA.TransformPosition(ConstraintA.DbgTargetPosA_A);
		SpaceA.RangeEnd = SpaceA.RangeStart - ConstraintA.DbgOffsetVec;
		SpaceA.TargetAlpha = ConstraintA.DbgFeasibilityAlpha;
		SpaceA.FeasibleRange = ConstraintA.DbgFeasibleRange;
		
		SpaceB.RangeStart = TgtTfmB.TransformPosition(ConstraintB.DbgTargetPosA_A);
		SpaceB.RangeEnd = SpaceB.RangeStart - ConstraintB.DbgOffsetVec;
		SpaceB.TargetAlpha = ConstraintB.DbgFeasibilityAlpha;
		SpaceB.FeasibleRange = ConstraintB.DbgFeasibleRange;
	}
}

void BuildSolverGoalDebugInfo(
	TArray<FDebugTargetSolveResult>& OutDebugSolveResults,
	const TArray<FRelativeConstraintSolveResult>& SolveResults,
	const TArray<FSolverNodeConstraint>& FrameConstraints,
	const FRelativeNodeTargetContainer& TargetContainer,
	const TArray<FNodeTargetFrameData>& NodeFrameData,
	const FPoseOverlay& TargetPose)
{
	const int32 NumTargets = TargetContainer.NumTargets();
	OutDebugSolveResults.Reset(NumTargets);

	for (int32 TargetIdx = 0; TargetIdx < NumTargets; ++TargetIdx)
	{
		const int32 NodeIdx = TargetContainer.GetNodeIndex(TargetIdx);
		const int32 TgtSkelIdx = NodeFrameData[NodeIdx].TargetSkelIndex;

		FDebugTargetSolveResult& DebugResult = OutDebugSolveResults.AddDefaulted_GetRef();
		if (!TargetPose.IsValidIndex(TgtSkelIdx))
		{
			continue;
		}

		const FRelativeConstraintSolveResult& SolveResult = SolveResults[TargetIdx];
		DebugResult.TargetPosition = TargetPose[TgtSkelIdx].GetLocation();
		DebugResult.BlendWeight = SolveResult.BlendWeight.GetMax();

		// Contribution offset = Constraint.Offset - SolverDelta so that GoalPosition + Offset
		// gives the edge's desired position independent of which goal position is used as anchor
		const FVector SolverDelta = SolveResult.BlendWeight * SolveResult.PositionDelta;

		TConstArrayView<int32> EffectActiveEdgeNodes = TargetContainer.GetEffectActiveEdgeNodes(TargetIdx);

		// TODO: Probably just store total weight in solve delta results
		double TotalWeight = 0.0;
		for (int32 ActiveEdgeNodeIdx : EffectActiveEdgeNodes)
		{
			TotalWeight += FrameConstraints[ActiveEdgeNodeIdx].Weight;
		}

		DebugResult.Contributions.Reserve(EffectActiveEdgeNodes.Num());
		for (int32 ActiveEdgeNodeIdx : EffectActiveEdgeNodes)
		{
			const FSolverNodeConstraint& Constraint = FrameConstraints[ActiveEdgeNodeIdx];
			if (FMath::IsNearlyZero(Constraint.Weight))
			{
				continue;
			}

			FDebugEdgeContribution& Contrib = DebugResult.Contributions.AddDefaulted_GetRef();
			Contrib.Offset = Constraint.Offset - SolverDelta;
			Contrib.RelativeWeight = TotalWeight > 0.0 ? Constraint.Weight / TotalWeight : 0.0;
		}
	}
}

void DrawConstraintVerts(
	FPrimitiveDrawInterface* PDI,
	const FTransform& BaseTransform,
	double Scale,
	const TArray<FDebugConstraintVerts>& PairVerts,
	bool bShowAllPairs)
{
	const FLinearColor ColorA_B = FLinearColor::Black;
	const FLinearColor ColorB_A = FLinearColor::Yellow;
	
	const float MarkerSize = FMath::Min(1.0f, static_cast<float>(Scale));
	for (const FDebugConstraintVerts& Pair : PairVerts)
	{
		const FLinearColor ColorA = (Pair.bBaked) ? FLinearColor::Blue : FLinearColor(0.0f, 1.0f, 0.6f);
		const FLinearColor ColorB = (Pair.bBaked) ? FLinearColor::Red : FLinearColor(1.0f, 0.45f, 0.0f);
		
		const float ColorScale = (!bShowAllPairs) ? FMath::Clamp(static_cast<float>(Pair.Weight), 0.0f, 1.0f) : 1.0f;
		if (FMath::IsNearlyZero(ColorScale))
		{
			continue;
		}

		const FTransform TfmA_A = FTransform(Pair.PosA_A) * BaseTransform;
		const FTransform TfmB_B = FTransform(Pair.PosB_B) * BaseTransform;

		IKRigDebugRendering::DrawWireCube(PDI, TfmA_A, ColorA * ColorScale, MarkerSize, MarkerSize);
		IKRigDebugRendering::DrawWireCube(PDI, TfmB_B, ColorB * ColorScale, MarkerSize, MarkerSize);

		if (Pair.bFullPos)
		{
			const FTransform TfmA_B = FTransform(Pair.PosA_B) * BaseTransform;
			const FTransform TfmB_A = FTransform(Pair.PosB_A) * BaseTransform;

			IKRigDebugRendering::DrawWireCube(PDI, TfmA_B, ColorA_B, MarkerSize, MarkerSize);
			IKRigDebugRendering::DrawWireCube(PDI, TfmB_A, ColorB_A, MarkerSize, MarkerSize);

			DrawDashedLine(PDI, TfmA_A.GetLocation(), TfmB_A.GetLocation(), FLinearColor::Black, 1.f, SDPG_Foreground);
			DrawDashedLine(PDI, TfmA_B.GetLocation(), TfmB_B.GetLocation(), FLinearColor::Black, 1.f, SDPG_Foreground);
			DrawDashedLine(PDI, TfmA_A.GetLocation(), TfmA_B.GetLocation(), FLinearColor::Yellow, 1.f, SDPG_Foreground);
			DrawDashedLine(PDI, TfmB_A.GetLocation(), TfmB_B.GetLocation(), FLinearColor::Red, 1.f, SDPG_Foreground);
		}
		else
		{
			DrawDashedLine(PDI, TfmA_A.GetLocation(), TfmB_B.GetLocation(), FLinearColor::Black * ColorScale, 1.f, SDPG_Foreground);
		}
	}
}

void DrawConstraintSpaces(
	FPrimitiveDrawInterface* PDI,
	const FTransform& BaseTransform,
	double Scale,
	const TArray<FDebugConstraintSpace>& PairSpaces)
{
	const float MarkerSize = 0.5f * FMath::Min(1.f, (float)Scale);
	for (const FDebugConstraintSpace& Space : PairSpaces)
	{
		// Skip degenerate ranges (e.g. normal/floor constraints)
		if (Space.RangeStart.Equals(Space.RangeEnd))
		{
			continue;
		}

		const FTransform TfmStart = FTransform(Space.RangeStart) * BaseTransform;
		const FTransform TfmEnd   = FTransform(Space.RangeEnd)   * BaseTransform;

		IKRigDebugRendering::DrawWireCube(PDI, TfmStart, FLinearColor::Red, MarkerSize, MarkerSize);
		IKRigDebugRendering::DrawWireCube(PDI, TfmEnd,   FLinearColor::Red, MarkerSize, MarkerSize);
		DrawDashedLine(PDI, TfmStart.GetLocation(), TfmEnd.GetLocation(), FLinearColor::Black, 1.f, SDPG_Foreground);

		const FVector TargetPos   = FMath::Lerp(Space.RangeStart, Space.RangeEnd, Space.TargetAlpha);
		const FVector FeasibleMin = FMath::Lerp(Space.RangeStart, Space.RangeEnd, Space.FeasibleRange.Min);
		const FVector FeasibleMax = FMath::Lerp(Space.RangeStart, Space.RangeEnd, Space.FeasibleRange.Max);

		IKRigDebugRendering::DrawWireCube(PDI, FTransform(TargetPos)   * BaseTransform, FLinearColor::Gray,   MarkerSize, MarkerSize);
		IKRigDebugRendering::DrawWireCube(PDI, FTransform(FeasibleMin) * BaseTransform, FLinearColor::Yellow, MarkerSize, MarkerSize);
		IKRigDebugRendering::DrawWireCube(PDI, FTransform(FeasibleMax) * BaseTransform, FLinearColor::Green,  MarkerSize, MarkerSize);
	}
}

void DrawSolverGoals(
	FPrimitiveDrawInterface* PDI,
	const FTransform& BaseTransform,
	double Scale,
	const TArray<FDebugTargetSolveResult>& DebugSolveResults)
{
	const float MarkerSize = FMath::Min(1.f, static_cast<float>(Scale));
	for (const FDebugTargetSolveResult& SolveResult : DebugSolveResults)
	{
		if (FMath::IsNearlyZero(SolveResult.BlendWeight))
		{
			continue;
		}

		const FTransform GoalTfm = FTransform(SolveResult.TargetPosition) * BaseTransform;
		const FVector GoalWorldPos = GoalTfm.GetLocation();

		const float BlendW = static_cast<float>(SolveResult.BlendWeight);
		// Yellow -> black as goal has lower blendweight
		const FLinearColor GoalColor = FLinearColor(BlendW, BlendW, 0.0f);
		IKRigDebugRendering::DrawWireCube(PDI, GoalTfm, GoalColor, MarkerSize, MarkerSize);

		const FLinearColor BaseContribColor = FLinearColor(1.0f, 0.3f, 0.0f);
		for (const FDebugEdgeContribution& Contrib : SolveResult.Contributions)
		{
			const float RelW = static_cast<float>(Contrib.RelativeWeight);
			if (FMath::IsNearlyZero(RelW))
			{
				continue;
			}
			
			const FLinearColor ContribColor = BaseContribColor * RelW;
			const FVector ContribWorldPos = BaseTransform.TransformPosition(SolveResult.TargetPosition + Contrib.Offset);

			IKRigDebugRendering::DrawWireCube(PDI, FTransform(ContribWorldPos), ContribColor, MarkerSize, MarkerSize);
			DrawDashedLine(PDI, ContribWorldPos, GoalWorldPos, FLinearColor::Black, 1.f, SDPG_Foreground);
		}
	}
}

#endif // WITH_EDITOR
