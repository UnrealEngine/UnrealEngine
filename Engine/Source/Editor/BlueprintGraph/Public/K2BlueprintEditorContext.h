// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/MathFwd.h"
#include "Templates/SharedPointerFwd.h"

class FSlateRect;
class IClassViewerFilter;
class UBlueprint;
class UEdGraph;
class UEdGraphNode;
class UEdGraphPin;
class UObject;
struct FSoftObjectPath;

/**
 * BlueprintGraph-owned abstraction of the Blueprint editor surface that BlueprintGraph code talks
 * to, cutting the BlueprintGraph->Kismet link dependency. Kismet's IBlueprintEditor derives from
 * this, so any Blueprint editor instance is an IK2BlueprintEditorContext.
 */
class IK2BlueprintEditorContext
{
public:
	/** True if the given object is not part of the current import scope (namespace features). */
	virtual bool IsNonImportedObject(const UObject* InObject) const = 0;
	virtual bool IsNonImportedObject(const FSoftObjectPath& InObject) const = 0;

	/** Returns the currently focused graph context, or nullptr if no graph is available. */
	virtual UEdGraph* GetFocusedGraph() const = 0;

	virtual void JumpToHyperlink(const UObject* ObjectReference, bool bRequestRename) = 0;
	virtual void JumpToPin(const UEdGraphPin* PinToFocusOn) = 0;

	/** Invokes the search UI and sets the mode and search terms optionally */
	virtual void SummonSearchUI(bool bSetFindWithinBlueprint, FString NewSearchTerms = FString(), bool bSelectFirstResult = false) = 0;

	virtual void AddToSelection(UEdGraphNode* InNode) = 0;
	virtual bool CanPasteNodes() const = 0;
	virtual void PasteNodesHere(UEdGraph* Graph, const FVector2f& Location) = 0;
	virtual bool GetBoundsForSelectedNodes(FSlateRect& Rect, float Padding) = 0;
	virtual int32 GetNumberOfSelectedNodes() const = 0;
	virtual void AnalyticsTrackNodeEvent(UBlueprint* Blueprint, UEdGraphNode* GraphNode, bool bNodeDelete = false) const = 0;
	virtual TSharedPtr<IClassViewerFilter> GetImportedClassViewerFilter() const = 0;

	/** Forwards FAssetEditorToolkit::FocusWindow on the editor. */
	virtual void FocusBlueprintEditorWindow() = 0;

	/** Forwards IBlueprintEditor::RefreshEditors with its default reason. */
	virtual void RefreshBlueprintEditor() = 0;

protected:
	~IK2BlueprintEditorContext() = default;
};
