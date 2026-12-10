// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Templates/SharedPointer.h"

class FDragDropOperation;
class FText;
struct FAssetData;

/**
 * Interface that resolves drag-drop operations into asset data and drives drop-feedback tooltips,
 * implemented by UnrealEd and registered as a raw-pointer singleton on module startup. Lets lower
 * widgets (e.g. SAssetDropTarget in EditorWidgets) handle actor/asset drag ops without depending on
 * the UnrealEd drag-drop framework.
 */
class IAssetDropTargetProvider
{
public:
	virtual ~IAssetDropTargetProvider() = default;

	/**
	 * Resolve the asset data represented by a drag operation (handles actor drag ops and asset drag ops).
	 * @param Operation			The drag-drop operation to inspect
	 * @param bOutRecognized	Set to true if the operation was a known op type
	 * @return The assets represented by the operation
	 */
	virtual TArray<FAssetData> GetDroppedAssets(const TSharedPtr<FDragDropOperation>& Operation, bool& bOutRecognized) const = 0;

	/** Set a drop-failure tooltip on a decorated drag op (no-op if the op isn't a decorated op). */
	virtual void SetDropFailureTooltip(const TSharedPtr<FDragDropOperation>& Operation, const FText& FailureReason) const = 0;

	/** Reset a decorated drag op's tooltip to its default (no-op if the op isn't a decorated op). */
	virtual void ResetDropTooltip(const TSharedPtr<FDragDropOperation>& Operation) const = 0;

	/** Set/Get the active implementation (registered by UnrealEd on startup). May be null if that module is not loaded. */
	static EDITORFRAMEWORK_API void Set(IAssetDropTargetProvider* InInstance);
	static EDITORFRAMEWORK_API IAssetDropTargetProvider* Get();
};
