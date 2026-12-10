// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Input/Reply.h"
#include "SubobjectEditorTreeNode.h"

class FDragDropEvent;
class FPropertyPath;
class ISCSEditorUICustomization;
class UBlueprint;
class UPrimitiveComponent;

DECLARE_DELEGATE_OneParam(FOnSubobjectEditorHighlightPropertyInDetailsView, const FPropertyPath&);

/**
 * Kismet-owned view of the subobject editor widget. Implemented by SSubobjectEditor in the
 * SubobjectEditor module so that blueprint-editor code can drive the widget through virtual
 * dispatch without linking against that module.
 */
class ISubobjectEditorWidget
{
public:
	DECLARE_DELEGATE_OneParam(FOnSelectionUpdated, const TArray<FSubobjectEditorTreeNodePtrType>&);
	DECLARE_DELEGATE_OneParam(FOnItemDoubleClicked, const FSubobjectEditorTreeNodePtrType);

	virtual ~ISubobjectEditorWidget() = default;

	/** Select the given tree node */
	virtual void SelectNode(FSubobjectEditorTreeNodePtrType InNodeToSelect, bool bIsCntrlDown) = 0;

	/** Select the root of the tree */
	virtual void SelectRoot() = 0;

	/** Clears the current selection */
	virtual void ClearSelection() = 0;

	/** Get the currently selected nodes from the tree sorted in order from parent to child */
	virtual TArray<FSubobjectEditorTreeNodePtrType> GetSelectedNodes() const = 0;

	/** Get the currently selected handles from the tree sorted in order from parent to child */
	virtual TArray<FSubobjectDataHandle> GetSelectedHandles() const = 0;

	/** Forces the details panel to refresh on the same objects */
	virtual void RefreshSelectionDetails() = 0;

	/** Refresh the type list presented by the add component button when clicked */
	virtual void RefreshComponentTypesList() = 0;

	/** Try to handle a drag-drop operation */
	virtual FReply TryHandleAssetDragDropOperation(const FDragDropEvent& DragDropEvent) = 0;

	/** Sets UI customizations of this SCSEditor. */
	virtual void SetUICustomization(TSharedPtr<ISCSEditorUICustomization> InUICustomization) = 0;

	/** Assigns a selection override delegate to the specified component */
	virtual void SetSelectionOverride(UPrimitiveComponent* PrimComponent) const = 0;

	/** Provides access to the Blueprint context that's being edited */
	virtual UBlueprint* GetBlueprint() const = 0;
};
