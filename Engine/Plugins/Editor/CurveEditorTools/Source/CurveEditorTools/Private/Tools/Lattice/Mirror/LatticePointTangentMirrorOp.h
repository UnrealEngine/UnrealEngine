// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Misc/Mirror/TangentMirrorSolver.h"

class FCurveEditor;
namespace UE::CurveEditor { class FTangentMirrorSolver; }
template<typename OptionalType> struct TOptional;

/** Implements mirroring functions based off of lattice tool's data. */
namespace UE::CurveEditorTools
{
class FLatticeDeformer2D;

/**
 * Provides functionality to drag a control point of a lattice grid and mirror the tangents accordingly.
 *
 * This implementation differs from dragging an edge: a falloff is applied to all tangents. Tangents are flattened the full amount the closer they are
 * to the dragged control point. Tangents of keys on the other side of the lattice grid are flattened less.
 * 
 * @note This operation only affects the tangents. Key positions must be adjusted separately using the lattice grid algorithm.
 */
class FLatticePointTangentsMirrorOp
{
public:

	/** @return Constructed instance that will mirror all keys in InDeformer. Returns valid if in a single celled grid. */
	static TOptional<FLatticePointTangentsMirrorOp> MakeFromDraggedControlPoint(
		int32 InControlPointIndex, const FLatticeDeformer2D& InDeformer, const FCurveEditor& InCurveEditor UE_LIFETIMEBOUND
		);

	/** Call with info about where the new control point is located. */
	void OnMovePoint(const FVector2D& InControlPoint);

private:

	/** Used to get and set key attributes */
	const FCurveEditor& CurveEditor;

	/** Computes the tangents */
	CurveEditor::FTangentMirrorSolver TangentMirrorSolver;

	/**
	 * Binds the curves to an array containing falloff values for each key. The array is equal lenght as FCurveTangentMirrorData::KeyHandles.
	 * The falloff values are between 1 and 0: 1 the closer the key is to the dragged control point and 0 on the other side.
	 * This is used so tangents closer the control point are flattened more.
	 */
	TMap<FCurveModelID, TArray<float>> CurveToFalloffValues;

	FLatticePointTangentsMirrorOp(
		const FCurveEditor& InCurveEditor, CurveEditor::FTangentMirrorSolver InSolver, TMap<FCurveModelID, TArray<float>> CurveToFalloffValues
		)
		: CurveEditor(InCurveEditor)
		, TangentMirrorSolver(MoveTemp(InSolver))
		, CurveToFalloffValues(MoveTemp(CurveToFalloffValues))
	{}
};
}