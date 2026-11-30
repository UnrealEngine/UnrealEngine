// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "EKeyMoveMode.h"
#include "ICurveEditorToolExtension.h"
#include "Math/Vector2D.h"
#include "UObject/UnrealType.h"

class FCurveEditor;

namespace UE::CurveEditorTools
{
/**
 * The Curve Editor's Lattice tool, for code that needs to read its lattice or react like its control point drag does (e.g. automation).
 *
 * The lattice is shown while the tool is active and at least two keys at different positions are selected in a view that has a size.
 * Control points are in absolute key space: X = FKeyPosition::InputValue (time in seconds), Y = FKeyPosition::OutputValue.
 * That is the view's curve space in the Absolute view mode.
 */
class ICurveEditorLatticeTool : public ICurveEditorToolExtension
{
public:

	/** @return Whether the tool shows its lattice over the selected keys, i.e. has a lattice and has placed it in the view. */
	virtual bool IsLatticeVisible() const = 0;

	/**
	 * @return The lattice's control points, or empty when the tool has no lattice.
	 * The points are a row-major matrix that starts at the top left (maximum value, minimum time). The lattice is a single cell,
	 * so they are its corners: 0 = top left, 1 = top right, 2 = bottom left, 3 = bottom right.
	 */
	virtual TConstArrayView<FVector2D> GetControlPoints() const = 0;

	/**
	 * What dragging a single control point does each time the pointer moves (InChangeType = Interactive) and when the drag
	 * finishes (InChangeType = ValueSet): moves the control point to InNewPosition and deforms the lattice's keys accordingly.
	 * When the drag finishes, also saves the lattice's shape so undoing restores it.
	 * The drag of a control point calls this; the drag opens the transaction and records the key changes, this does not.
	 * Does nothing when the tool has no lattice or InControlPointIndex is out of range.
	 *
	 * @param InControlPointIndex Index into GetControlPoints().
	 * @param InNewPosition The control point's new position, in the space of GetControlPoints().
	 * @param InChangeType Interactive while the drag is in progress, ValueSet when it finishes.
	 * @param InSnapMode Which axes the keys keep their drag start positions in, as a Shift-constrained drag does.
	 */
	virtual void HandleDragControlPoint(
		int32 InControlPointIndex, const FVector2D& InNewPosition, EPropertyChangeType::Type InChangeType, EKeyMoveMode InSnapMode
		) = 0;
};

/** @return The Lattice tool registered on InCurveEditor, or nullptr if it has none or the CurveEditorTools module is not loaded. */
CURVEEDITORTOOLS_API ICurveEditorLatticeTool* FindLatticeTool(const FCurveEditor& InCurveEditor);
}
