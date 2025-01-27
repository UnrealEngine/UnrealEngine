// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MirrorUtils.h"
#include "HAL/Platform.h"
#include "Tools/Lattice/Misc/LatticeUtils.h"
#include "Misc/Mirror/TangentMirrorSolver.h"

class FCurveEditor;
namespace UE::CurveEditor { class FTangentMirrorSolver; }
template<typename OptionalType> struct TOptional;

/** Implements mirroring functions based off of lattice tool's data. */
namespace UE::CurveEditorTools
{
class FLatticeDeformer2D;
	
/**
 * Provides functionality to drag the top or bottom edge of a lattice grid and mirror the tangents accordingly.
 * @note This operation only affects the tangents. Key positions must be adjusted separately using the lattice grid algorithm.
 */
class FLatticeEdgeTangentsMirrorOp
{
public:

	/** @return Constructed instance that will mirror all keys in InDeformer. Returns valid if the edge is a top or bottom edge in a single celled grid. */
	static TOptional<FLatticeEdgeTangentsMirrorOp> MakeFromDraggedEdge(
		int32 InEdgeIndex, const FLatticeDeformer2D& InDeformer, const FCurveEditor& InCurveEditor UE_LIFETIMEBOUND
		);

	/** Call with info about where the new edge is located. */
	void OnMoveEdge(TConstArrayView<FVector2D> InNewEdge);
	
private:

	/** Used to get and set key attributes */
	const FCurveEditor& CurveEditor;
	/** Edge type of the dragged edge. Important for determining height of sloped edges. */
	const EMirroredEdgeType EdgeType;
	
	/** Computes the tangents */
	CurveEditor::FTangentMirrorSolver TangentMirrorSolver;
	
	FLatticeEdgeTangentsMirrorOp(const FCurveEditor& InCurveEditor, const EMirroredEdgeType InEdgeType, CurveEditor::FTangentMirrorSolver InSolver)
		: CurveEditor(InCurveEditor)
		, EdgeType(InEdgeType)
		, TangentMirrorSolver(MoveTemp(InSolver))
	{}
};
}
