// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
 * The Curve Editor's Lattice tool, for code that needs to read its lattice or drag its control points (e.g. automation).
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
	 * Starts dragging a control point, as pressing it and moving the pointer past the drag threshold does: opens the
	 * "Move control point" transaction, starts recording the key changes and anchors the keys' drag start positions.
	 * Move the control point with HandleDragControlPoint and finish with EndDragControlPoint.
	 *
	 * @param InControlPointIndex Index into GetControlPoints().
	 * @return Whether the drag started. False, and nothing changes, when the lattice is not shown, InControlPointIndex is out
	 * of range, or a drag (or a press on the lattice) is already in progress.
	 */
	virtual bool BeginDragControlPoint(int32 InControlPointIndex) = 0;

	/**
	 * What dragging a single control point does each time the pointer moves (InChangeType = Interactive) and when the drag
	 * finishes (InChangeType = ValueSet): moves the control point to InNewPosition and deforms the lattice's keys accordingly.
	 * When the drag finishes, also saves the lattice's shape so undoing restores it.
	 * Call this between BeginDragControlPoint and EndDragControlPoint, with the same InControlPointIndex, or from inside a pointer
	 * drag of that control point (which is what the pointer drag does). The drag owns the transaction and the key change recording.
	 * Does nothing when no drag is in progress, the tool has no lattice or InControlPointIndex is out of range.
	 *
	 * @param InControlPointIndex Index into GetControlPoints().
	 * @param InNewPosition The control point's new position, in the space of GetControlPoints().
	 * @param InChangeType Interactive while the drag is in progress, ValueSet when it finishes.
	 * @param InSnapMode Which axes the keys keep their drag start positions in, as a Shift-constrained drag does.
	 */
	virtual void HandleDragControlPoint(
		int32 InControlPointIndex, const FVector2D& InNewPosition, EPropertyChangeType::Type InChangeType, EKeyMoveMode InSnapMode
		) = 0;

	/**
	 * Ends the drag started by BeginDragControlPoint, as releasing the pointer does: closes the transaction and the key change
	 * recording, and hides the lattice if the keys no longer span an area. Call HandleDragControlPoint with ValueSet first, as
	 * the pointer drag does when it is released. Does nothing when no drag started by BeginDragControlPoint is in progress.
	 */
	virtual void EndDragControlPoint() = 0;

	/**
	 * What double-clicking the centre of the lattice does: in a "Flip curves" transaction, mirrors the lattice's keys across
	 * the horizontal line through the middle of their values, places a new lattice around them and saves its shape so undoing
	 * restores it.
	 *
	 * @return Whether the keys were flipped. False, and nothing changes, when the lattice is not shown or a drag (or a press on
	 * the lattice) is in progress.
	 */
	virtual bool FlipCurves() = 0;
};

/** @return The Lattice tool registered on InCurveEditor, or nullptr if it has none or the CurveEditorTools module is not loaded. */
CURVEEDITORTOOLS_API ICurveEditorLatticeTool* FindLatticeTool(const FCurveEditor& InCurveEditor);
}
