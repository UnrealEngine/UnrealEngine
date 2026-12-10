// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DragOpData.h"
#include "Misc/Optional.h"

namespace UE::CurveEditorTools
{
class FDragOpManager;

/**
 * Keeps the drag operation that FDragOpManager::StartDragOp started active for as long as it lives. Destroying it ends the
 * operation, which closes the operation's transaction and key change recording (~FDragOpData), so the operation cannot
 * outlive whatever holds this. The FDragOpManager must outlive it.
 */
class FScopedDragOp
{
public:

	explicit FScopedDragOp(FDragOpManager& InManager);
	FScopedDragOp(FScopedDragOp&& Other);
	FScopedDragOp& operator=(FScopedDragOp&& Other);
	FScopedDragOp(const FScopedDragOp&) = delete;
	FScopedDragOp& operator=(const FScopedDragOp&) = delete;
	~FScopedDragOp();

	/** @return The drag operation this keeps active. */
	FDragOpData& Get() const;

private:

	/** Null once moved from. */
	FDragOpManager* Manager;

	/** Ends the drag operation, if this still holds it. */
	void EndDragOp();
};

/**
 * Lets the Lattice tool have only one drag operation (FDragOpData) at a time, whether the pointer or code
 * (ICurveEditorLatticeTool::BeginDragControlPoint) started it.
 */
class FDragOpManager
{
public:

	/**
	 * Makes InDragOp the active drag operation.
	 * @return The scope that keeps InDragOp active, or unset (and InDragOp is destroyed) if a drag operation is already active.
	 */
	TOptional<FScopedDragOp> StartDragOp(FDragOpData&& InDragOp);

	bool IsDragOpActive() const { return ActiveDragOp.IsSet(); }
	/** @return The active drag operation. Only call this while IsDragOpActive(). */
	FDragOpData& GetActiveDragOp() { return ActiveDragOp.GetValue(); }

private:

	friend FScopedDragOp;

	/** Set between StartDragOp and the destruction of the FScopedDragOp it returned. */
	TOptional<FDragOpData> ActiveDragOp;
};
}
