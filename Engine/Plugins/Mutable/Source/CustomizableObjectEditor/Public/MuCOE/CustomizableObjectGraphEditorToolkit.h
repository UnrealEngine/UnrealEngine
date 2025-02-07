// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/NotifyHook.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "BlueprintUtilities.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraphUtilities.h"
#include "GraphEditor.h"
#include "GraphEditorActions.h"
#include "ScopedTransaction.h"

class UClass;
class UCustomizableObjectNode;

// Public interface to Customizable Object Editor
class FCustomizableObjectGraphEditorToolkit : public FAssetEditorToolkit, public FNotifyHook
{
public:
	
	/** Searches a node that contains the inserted word */
	void OnEnterText(const FText& NewText, ETextCommit::Type TextType);
	void FindProperty(const FProperty* Property, const void* InContainer, const FString& FindString, const UObject& Context, bool& bFound);
	void LogSearchResult(const UObject& Context, const FString& Type, bool bIsFirst, const FString& Result) const;


	// Graph Node Actions --------------------------
	void SelectNode(const UEdGraphNode* Node);
		
	void DeleteSelectedNodes();
	bool CanDeleteNodes() const;
	
	void DuplicateSelectedNodes();
	bool CanDuplicateSelectedNodes() const;
		
	void OnNodeTitleCommitted(const FText& NewText, ETextCommit::Type CommitInfo, UEdGraphNode* NodeBeingChanged);
	
	void CopySelectedNodes();
	bool CanCopyNodes() const;
	
	void PasteNodes();
	void PasteNodesHere(const FVector2D& Location);
	bool CanPasteNodes() const;
	
	void CutSelectedNodes();
	bool CanCutNodes() const;

	void OnRenameNode();
	bool CanRenameNodes() const;

	void CreateCommentBoxFromKey();
	UEdGraphNode* CreateCommentBox(const FVector2D& NodePos);

	void OnNodeDoubleClicked(UEdGraphNode* Node);

	// ------------------------------------------

	/** Creates a new graph editor widget 
	* @param InGraph is the graph that will be represented in the graph editor.
	* @param InEvents are custom events occurring in/on the graph.
	*/
	void CreateGraphEditorWidget(UEdGraph* InGraph, SGraphEditor::FGraphEditorEvents& InEvents);

public:

	/** Pointer to the graph editor widget */
	TSharedPtr<SGraphEditor> GraphEditor;

private:

	/** Command list for the graph editor */
	TSharedPtr<FUICommandList> GraphEditorCommands;
};
