// Copyright Epic Games, Inc. All Rights Reserved.

#include "LatticeEdgeTangentMirrorOp.h"

#include "Tools/Lattice/LatticeDeformer2D.h"
#include "Tools/Lattice/Misc/LatticeUtils.h"
#include "MirrorUtils.h"
#include "Misc/Mirror/TangentMirrorSolver.h"
#include "Misc/Optional.h"

namespace UE::CurveEditorTools
{
namespace MirrorEdgeDetail
{
static bool CanUseEdgeForMirroring(int32 InEdgeIndex, const FLatticeDeformer2D& InDeformer)
{
	const bool bCorrectEdge = InEdgeIndex == GetEdgeIndexInSingleCellGrid(ELatticeEdgeType::Top)
		|| InEdgeIndex == GetEdgeIndexInSingleCellGrid(ELatticeEdgeType::Bottom);
	return bCorrectEdge && InDeformer.NumCells() == 1;
}
	
static void GetDragStartAndMidpointHeights(
	int32 InEdgeIndex, const FLatticeDeformer2D& InDeformer, EMirroredEdgeType& OutEdgeType, double& OutDragStartHeight, double& OutMidPointHeight
)
{
	constexpr int32 TopIndex = GetEdgeIndexInSingleCellGrid(ELatticeEdgeType::Top);
	const bool bIsTopEdge = TopIndex == InEdgeIndex;
	const int32 OppositeEdgeIndex = bIsTopEdge ? GetEdgeIndexInSingleCellGrid(ELatticeEdgeType::Bottom) : TopIndex;

	const auto[StartVertIndex, EndVertIndex] = InDeformer.GetEdgeIndices(InEdgeIndex);
	const auto[OppositeStartVertIndex, OppositeEndVertIndex] = InDeformer.GetEdgeIndices(OppositeEdgeIndex);

	const TConstArrayView<FVector2D> ControlPoints = InDeformer.GetControlPoints();
	OutEdgeType = bIsTopEdge ? EMirroredEdgeType::Top : EMirroredEdgeType::Bottom;
	OutDragStartHeight = ChooseConsistentEdgeVert(OutEdgeType, ControlPoints[StartVertIndex], ControlPoints[EndVertIndex]);
	OutMidPointHeight = ChooseConsistentEdgeVert(OutEdgeType, ControlPoints[OppositeStartVertIndex], ControlPoints[OppositeEndVertIndex]);
}
}

TOptional<FLatticeEdgeTangentsMirrorOp> FLatticeEdgeTangentsMirrorOp::MakeFromDraggedEdge(
	int32 InEdgeIndex, const FLatticeDeformer2D& InDeformer, const FCurveEditor& InCurveEditor
	)
{
	if (MirrorEdgeDetail::CanUseEdgeForMirroring(InEdgeIndex, InDeformer))
	{
		EMirroredEdgeType EdgeType;
		double DragStartHeight, MidPointHeight;
		MirrorEdgeDetail::GetDragStartAndMidpointHeights(InEdgeIndex, InDeformer, EdgeType, DragStartHeight, MidPointHeight);

		CurveEditor::FTangentMirrorSolver TangentSolver(DragStartHeight, MidPointHeight);
		bool bAtLeastOne = false;
		for (const TPair<FCurveModelID, TArray<FKeyHandle>>& Pair : SplitKeysInCurves(InDeformer.GetKeyIdsInCell(0)))
		{
			bAtLeastOne |= TangentSolver.AddTangents(InCurveEditor, Pair.Key, Pair.Value);
		}

		if (bAtLeastOne)
		{
			return FLatticeEdgeTangentsMirrorOp(InCurveEditor, EdgeType, MoveTemp(TangentSolver));
		}
	}
	return {};
}

void FLatticeEdgeTangentsMirrorOp::OnMoveEdge(TConstArrayView<FVector2D> InNewEdge)
{
	if (ensureMsgf(InNewEdge.Num() == 2, TEXT("We expected an edge")))
	{
		TangentMirrorSolver.OnMoveEdge(CurveEditor,  ChooseConsistentEdgeVert(EdgeType, InNewEdge[0], InNewEdge[1]));
	}
}
}