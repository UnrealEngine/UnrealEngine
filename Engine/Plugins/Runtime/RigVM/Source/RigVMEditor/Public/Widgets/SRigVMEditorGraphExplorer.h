// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Framework/Commands/Commands.h"
#include "RigVMModel/RigVMGraph.h"

class SRigVMEditorGraphExplorerTreeView;
//
class URigVMGraph;
class URigVMEdGraph;
class FRigVMEditor;
class SGraphActionMenu;
struct FCreateWidgetForActionData;
class FRigVMEditorGraphExplorerTreeElement;

class FMenuBuilder;
class SSearchBox;
//

class FRigVMEditorGraphExplorerCommands : public TCommands<FRigVMEditorGraphExplorerCommands>
{
public:
	FRigVMEditorGraphExplorerCommands();

	TSharedPtr<FUICommandInfo> OpenGraph;
	TSharedPtr<FUICommandInfo> OpenGraphInNewTab;
	TSharedPtr<FUICommandInfo> CreateGraph;
	TSharedPtr<FUICommandInfo> DeleteGraph;

	void RegisterCommands() override;
};

class SRigVMEditorGraphExplorer :
	public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SRigVMEditorGraphExplorer) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TWeakPtr<FRigVMEditor> InRigVMEditor);
	~SRigVMEditorGraphExplorer();

	// Refresh the graph action menu.
	void Refresh();

	// SWidget overrides
	void Tick(const FGeometry& InAllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	
	void RegisterCommands();
	void CreateWidgets();

	// Add new menu
	TSharedRef<SWidget> CreateAddNewMenuWidget();
	void BuildAddNewMenu(FMenuBuilder& MenuBuilder);

	TArray<const URigVMGraph*> GetRootGraphs() const;
	TArray<const URigVMGraph*> GetChildrenGraphs(const FString& InParentGraphPath) const;
	TArray<URigVMNode*> GetEventNodesInGraph(const FString& InParentGraphPath) const;
	FText GetGraphDisplayName(const FString& InGraphPath) const;
	FText GetEventDisplayName(const FString& InNodePath) const;
	const FSlateBrush* GetGraphIcon(const FString& InGraphPath) const;
	FText GetGraphTooltip(const FString& InGraphPath) const;
	void OnGraphClicked(const FString& InGraphPath);
	void OnEventClicked(const FString& InEventPath);
	void OnGraphDoubleClicked(const FString& InGraphPath);
	void OnEventDoubleClicked(const FString& InEventPath);
	
	TSharedPtr<SWidget> OnContextMenuOpening();
	
	void OnCopy();
	bool CanCopy() const;
	void OnCut();
	bool CanCut() const;
	void OnPasteGeneric();
	bool CanPasteGeneric() const;



	/** Support functions for view options for Show Empty Sections */
	void OnToggleShowEmptySections();
	bool IsShowingEmptySections() const;

	// Command functions
	void OnOpenGraph(bool bOnNewTab = false);
	bool CanOpenGraph();

	void OnCreateGraph();
	bool CanCreateGraph();
	
	void OnDeleteEntry();
	bool CanDeleteEntry();

	void OnRenameEntry();
	bool CanRenameEntry();
	bool OnRenameGraph(const FString& InOldPath, const FString& InNewPath);
	bool OnCanRenameGraph(const FString& InOldPath, const FString& InNewPath, FText& OutErrorMessage);

	void OnFindReference(bool bSearchAllBlueprints);
	bool CanFindReference() const;

	void HandleSelectionChanged(TSharedPtr<FRigVMEditorGraphExplorerTreeElement> Selection, ESelectInfo::Type SelectInfo);

	TWeakPtr<FRigVMEditor> RigVMEditor;

	TSharedPtr<SRigVMEditorGraphExplorerTreeView> TreeView;

	TSharedPtr<SSearchBox> FilterBox;

	bool bShowEmptySections = true;
};

