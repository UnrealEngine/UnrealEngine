// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SRigVMEditorGraphExplorer.h"

#include "Editor/RigVMEditor.h"
#include "EdGraph/RigVMEdGraphSchema.h"
#include "Widgets/SRigVMEditorGraphExplorerTreeView.h"

#include "Framework/Commands/GenericCommands.h"
#include "Widgets/Input/SSearchBox.h"
#include "SPositiveActionButton.h"
#include "EdGraphSchema_K2_Actions.h"

// Ick.
#include "GraphActionNode.h"
#include "GraphEditorActions.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "RigVMModel/Nodes/RigVMAggregateNode.h"


#define LOCTEXT_NAMESPACE "RigVMGraphExplorer"


FRigVMEditorGraphExplorerCommands::FRigVMEditorGraphExplorerCommands()
	: TCommands<FRigVMEditorGraphExplorerCommands>(
          TEXT("RigVMEditorGraphExplorer"), NSLOCTEXT("Contexts", "Explorer", "Explorer"),
          NAME_None, FAppStyle::GetAppStyleSetName())
{
}


void FRigVMEditorGraphExplorerCommands::RegisterCommands()
{
	UI_COMMAND(OpenGraph, "Open Graph", "Opens up this graph in the editor.", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(OpenGraphInNewTab, "Open Graph In New Tab", "Opens up this graph in a new tab.", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(CreateGraph, "Add New Graph", "Create a new graph and show it in the editor.", EUserInterfaceActionType::Button, FInputChord());
}


void SRigVMEditorGraphExplorer::Construct(const FArguments& InArgs, TWeakPtr<FRigVMEditor> InRigVMEditor)
{
	RigVMEditor = InRigVMEditor;

	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();
	if (Editor)
	{
		Editor->OnRefresh().AddRaw(this, &SRigVMEditorGraphExplorer::Refresh);
	}

	RegisterCommands();

	CreateWidgets();
}


SRigVMEditorGraphExplorer::~SRigVMEditorGraphExplorer()
{
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();
	if (Editor)
	{
		Editor->OnRefresh().RemoveAll(this);
	}
}

void SRigVMEditorGraphExplorer::Refresh()
{
	TreeView->RefreshTreeView(true);
}

void SRigVMEditorGraphExplorer::Tick(const FGeometry& InAllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(InAllottedGeometry, InCurrentTime, InDeltaTime);
}

void SRigVMEditorGraphExplorer::RegisterCommands()
{
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();

	if (Editor)
	{
		TSharedPtr<FUICommandList> ToolKitCommandList = Editor->GetToolkitCommands();

		ToolKitCommandList->MapAction(FRigVMEditorGraphExplorerCommands::Get().OpenGraph,
		    FExecuteAction::CreateSP(this, &SRigVMEditorGraphExplorer::OnOpenGraph, false),
			FCanExecuteAction(), FGetActionCheckState(),
			FIsActionButtonVisible::CreateSP(this, &SRigVMEditorGraphExplorer::CanOpenGraph));

		ToolKitCommandList->MapAction(FRigVMEditorGraphExplorerCommands::Get().OpenGraphInNewTab,
			FExecuteAction::CreateSP(this, &SRigVMEditorGraphExplorer::OnOpenGraph, true),
			FCanExecuteAction(), FGetActionCheckState(),
			FIsActionButtonVisible::CreateSP(this, &SRigVMEditorGraphExplorer::CanOpenGraph));

		ToolKitCommandList->MapAction(FRigVMEditorGraphExplorerCommands::Get().CreateGraph,
			FExecuteAction::CreateSP(this, &SRigVMEditorGraphExplorer::OnCreateGraph),
			FCanExecuteAction::CreateSP(this, &SRigVMEditorGraphExplorer::CanCreateGraph)
			);

		ToolKitCommandList->MapAction(FGenericCommands::Get().Rename,
			FExecuteAction::CreateSP(this, &SRigVMEditorGraphExplorer::OnRenameEntry),
			FCanExecuteAction::CreateSP(this, &SRigVMEditorGraphExplorer::CanRenameEntry));

		ToolKitCommandList->MapAction(FGenericCommands::Get().Copy,
			FExecuteAction::CreateSP(this, &SRigVMEditorGraphExplorer::OnCopy),
			FCanExecuteAction::CreateSP(this, &SRigVMEditorGraphExplorer::CanCopy));
		
		ToolKitCommandList->MapAction(FGenericCommands::Get().Cut,
			FExecuteAction::CreateSP(this, &SRigVMEditorGraphExplorer::OnCut),
			FCanExecuteAction::CreateSP(this, &SRigVMEditorGraphExplorer::CanCut));

		ToolKitCommandList->MapAction(FGenericCommands::Get().Paste,
			FExecuteAction::CreateSP(this, &SRigVMEditorGraphExplorer::OnPasteGeneric),
			FCanExecuteAction(), FIsActionChecked(),
			FIsActionButtonVisible::CreateSP(this, &SRigVMEditorGraphExplorer::CanPasteGeneric));

		ToolKitCommandList->MapAction(FGenericCommands::Get().Delete,
			FExecuteAction::CreateSP(this, &SRigVMEditorGraphExplorer::OnDeleteEntry),
			FCanExecuteAction::CreateSP(this, &SRigVMEditorGraphExplorer::CanDeleteEntry));

		ToolKitCommandList->MapAction( FGraphEditorCommands::Get().FindReferences,
			FExecuteAction::CreateSP(this, &SRigVMEditorGraphExplorer::OnFindReference, /*bSearchAllBlueprints=*/false),
			FCanExecuteAction(),
			FIsActionChecked(),
			FIsActionButtonVisible::CreateSP(this, &SRigVMEditorGraphExplorer::CanFindReference) );
	}
}

void SRigVMEditorGraphExplorer::CreateWidgets()
{
	TSharedPtr<SWidget> AddNewMenu = SNew(SPositiveActionButton)
		.ToolTipText(LOCTEXT("AddNewToolTip", "Add a new item."))
		.OnGetMenuContent(this, &SRigVMEditorGraphExplorer::CreateAddNewMenuWidget)
		.Icon(FAppStyle::GetBrush("Plus"))
		.Text(LOCTEXT("AddNew", "Add"));

	FMenuBuilder ViewOptions(true, nullptr);

	ViewOptions.AddMenuEntry(
	    LOCTEXT("ShowEmptySections", "Show Empty Sections"),
	    LOCTEXT("ShowEmptySectionsTooltip", "Should we show empty sections? eg. Graphs, Functions...etc."),
	    FSlateIcon(),
	    FUIAction(
	        FExecuteAction::CreateSP(this, &SRigVMEditorGraphExplorer::OnToggleShowEmptySections),
	        FCanExecuteAction(),
	        FIsActionChecked::CreateSP(this, &SRigVMEditorGraphExplorer::IsShowingEmptySections)),
	    NAME_None,
	    EUserInterfaceActionType::ToggleButton,
	    TEXT("RigVMGraphExplorer_ShowEmptySections"));

	SAssignNew(FilterBox, SSearchBox)
	    .OnTextChanged_Lambda([this](const FText& InFilterText) { TreeView->FilterText = InFilterText; TreeView->RefreshTreeView(); } );


	FRigVMEditorGraphExplorerTreeDelegates Delegates;
	Delegates.OnGetRootGraphs = FOnGetRootGraphs::CreateSP(this, &SRigVMEditorGraphExplorer::GetRootGraphs);
	Delegates.OnGetChildrenGraphs = FOnGetChildrenGraphs::CreateSP(this, &SRigVMEditorGraphExplorer::GetChildrenGraphs);
	Delegates.OnGetEventNodesInGraph = FOnGetEventNodesInGraph::CreateSP(this, &SRigVMEditorGraphExplorer::GetEventNodesInGraph);
	Delegates.OnGetGraphDisplayName = FOnGetGraphDisplayName::CreateSP(this, &SRigVMEditorGraphExplorer::GetGraphDisplayName);
	Delegates.OnGetEventDisplayName = FOnGetEventDisplayName::CreateSP(this, &SRigVMEditorGraphExplorer::GetEventDisplayName);
	Delegates.OnGetGraphIcon = FOnGetGraphIcon::CreateSP(this, &SRigVMEditorGraphExplorer::GetGraphIcon);
	Delegates.OnGetGraphTooltip = FOnGetGraphTooltip::CreateSP(this, &SRigVMEditorGraphExplorer::GetGraphTooltip);
	Delegates.OnGraphClicked = FOnGraphClicked::CreateSP(this, &SRigVMEditorGraphExplorer::OnGraphClicked);
	Delegates.OnEventClicked = FOnEventClicked::CreateSP(this, &SRigVMEditorGraphExplorer::OnEventClicked);
	Delegates.OnGraphDoubleClicked = FOnGraphDoubleClicked::CreateSP(this, &SRigVMEditorGraphExplorer::OnGraphDoubleClicked);
	Delegates.OnEventDoubleClicked = FOnEventDoubleClicked::CreateSP(this, &SRigVMEditorGraphExplorer::OnEventDoubleClicked);
	Delegates.OnCreateGraph = FOnCreateGraph::CreateSP(this, &SRigVMEditorGraphExplorer::OnCreateGraph);
	Delegates.OnRenameGraph = FOnRenameGraph::CreateSP(this, &SRigVMEditorGraphExplorer::OnRenameGraph);
	Delegates.OnCanRenameGraph = FOnCanRenameGraph::CreateSP(this, &SRigVMEditorGraphExplorer::OnCanRenameGraph);
	Delegates.OnRequestContextMenu = FOnRequestContextMenu::CreateSP(this, &SRigVMEditorGraphExplorer::OnContextMenuOpening);
	
	Delegates.OnSelectionChanged = FOnGraphExplorerSelectionChanged::CreateSP(this, &SRigVMEditorGraphExplorer::HandleSelectionChanged);
	
	SAssignNew(TreeView, SRigVMEditorGraphExplorerTreeView)
		.RigTreeDelegates(Delegates)
	;

	// now piece together all the content for this widget
	ChildSlot
	[
		SNew(SVerticalBox)
	    + SVerticalBox::Slot()
	    .AutoHeight()
	    [
			SNew(SBorder)
	        .Padding(4.0f)
	        .BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
	        [
				SNew(SVerticalBox)
	            + SVerticalBox::Slot()
	            .AutoHeight()
	            [
					SNew(SHorizontalBox)
	                + SHorizontalBox::Slot()
	                .AutoWidth()
	                .Padding(0, 0, 2, 0)
	                [
						AddNewMenu.ToSharedRef()
					]
	                + SHorizontalBox::Slot()
	                .FillWidth(1.0f)
	                .VAlign(VAlign_Center)
	                [
						FilterBox.ToSharedRef()
					]
	                + SHorizontalBox::Slot()
	                .AutoWidth()
	                .Padding(2, 0, 0, 0)
	                [
						SNew(SComboButton)
		                .ButtonStyle(FAppStyle::Get(), "SimpleButton")
	                    .ComboButtonStyle(FAppStyle::Get(), "ToolbarComboButton")
	                    .ForegroundColor(FSlateColor::UseForeground())
	                    .HasDownArrow(false)
	                    .ContentPadding(0)
	                    .AddMetaData<FTagMetaData>(FTagMetaData(TEXT("ViewOptions")))
	                    .MenuContent()
	                    [
							ViewOptions.MakeWidget()
						]
	                    .ButtonContent()
	                    [
	                    	SNew(SImage)
							.Image(FAppStyle::GetBrush("Icons.Settings"))
							.ColorAndOpacity(FSlateColor::UseForeground())
						]
					]
				]
			]
		]
	    + SVerticalBox::Slot()
	    .FillHeight(1.0f)
	    [
			TreeView.ToSharedRef()
		]
	];

	Refresh();
}


TSharedRef<SWidget> SRigVMEditorGraphExplorer::CreateAddNewMenuWidget()
{
	FMenuBuilder MenuBuilder(/* bShouldCloseWindowAfterMenuSelection= */true, RigVMEditor.Pin()->GetToolkitCommands());

	BuildAddNewMenu(MenuBuilder);

	return MenuBuilder.MakeWidget();
}


void SRigVMEditorGraphExplorer::BuildAddNewMenu(FMenuBuilder& MenuBuilder)
{
	MenuBuilder.BeginSection("AddNewItem", LOCTEXT("AddOperations", "Add New"));
	MenuBuilder.AddMenuEntry(FRigVMEditorGraphExplorerCommands::Get().CreateGraph);
	
	MenuBuilder.EndSection();
}

TArray<const URigVMGraph*> SRigVMEditorGraphExplorer::GetRootGraphs() const
{
	TArray<const URigVMGraph*> Graphs;
	
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();
	if (!Editor)
	{
		return Graphs;
	}

	FRigVMClient* RigVMClient = Editor->GetRigVMBlueprint()->GetRigVMClient();
	for (URigVMGraph* Graph : RigVMClient->GetModels())
	{
		Graphs.Add(Graph);
	}

	return Graphs;
}

TArray<const URigVMGraph*> SRigVMEditorGraphExplorer::GetChildrenGraphs(const FString& InParentGraphPath) const
{
	TArray<const URigVMGraph*> Children;
	
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();
	if (!Editor)
	{
		return Children;
	}

	FRigVMClient* RigVMClient = Editor->GetRigVMBlueprint()->GetRigVMClient();
	URigVMGraph* ParentGraph = RigVMClient->GetModel(InParentGraphPath);
	if (!ParentGraph)
	{
		return Children;
	}

	TArray<URigVMGraph*> ContainedGraphs = ParentGraph->GetContainedGraphs();
	Children.Reserve(ContainedGraphs.Num());
	for (URigVMGraph* Child : ContainedGraphs)
	{
		// Do not show contained graphs of aggregate nodes
		if (URigVMAggregateNode* CollapseNode = Cast<URigVMAggregateNode>(Child->GetOuter()))
		{
			continue;
		}
		Children.Add(Child);
	}
	
	return Children;
}

TArray<URigVMNode*> SRigVMEditorGraphExplorer::GetEventNodesInGraph(const FString& InParentGraphPath) const
{
	TArray<URigVMNode*> Events;
	
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();
	if (!Editor)
	{
		return Events;
	}

	FRigVMClient* RigVMClient = Editor->GetRigVMBlueprint()->GetRigVMClient();
	URigVMGraph* ParentGraph = RigVMClient->GetModel(InParentGraphPath);
	if (!ParentGraph)
	{
		return Events;
	}

	if (!ParentGraph->IsTopLevelGraph())
	{
		return Events;
	}
	
	if (ParentGraph->IsA<URigVMFunctionLibrary>())
	{
		return Events;
	}

	for (URigVMNode* Node : ParentGraph->GetNodes())
	{
		if (Node->IsEvent())
		{
			Events.Add(Node);
		}
	}

	return Events;
}

FText SRigVMEditorGraphExplorer::GetGraphDisplayName(const FString& InGraphPath) const
{
	FText DisplayName;
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();
	if (!Editor)
	{
		return DisplayName;
	}

	FRigVMClient* RigVMClient = Editor->GetRigVMBlueprint()->GetRigVMClient();
	if (const URigVMGraph* Graph = RigVMClient->GetModel(InGraphPath))
	{
		const URigVMEdGraphSchema* EdSchema = GetDefault<URigVMEdGraphSchema>();
		FGraphDisplayInfo DisplayInfo;
		UEdGraph* EdGraph = Editor->GetRigVMBlueprint()->GetEdGraph(Graph);
		EdSchema->GetGraphDisplayInformation(*EdGraph, DisplayInfo);

		DisplayName = DisplayInfo.DisplayName;
	}
	
	return DisplayName;
}

FText SRigVMEditorGraphExplorer::GetEventDisplayName(const FString& InNodePath) const
{
	FText DisplayName;
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();
	if (!Editor)
	{
		return DisplayName;
	}

	FRigVMClient* RigVMClient = Editor->GetRigVMBlueprint()->GetRigVMClient();
	if (const URigVMNode* Node = RigVMClient->FindNode(InNodePath))
	{
		DisplayName = FText::FromName(Node->GetEventName());
	}
	
	return DisplayName;
}

const FSlateBrush* SRigVMEditorGraphExplorer::GetGraphIcon(const FString& InGraphPath) const
{
	const FSlateBrush* Brush = nullptr;
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();
	if (!Editor)
	{
		return Brush;
	}

	FRigVMClient* RigVMClient = Editor->GetRigVMBlueprint()->GetRigVMClient();
	if (const URigVMGraph* Graph = RigVMClient->GetModel(InGraphPath))
	{
		if (Graph->IsRootGraph())
		{
			return FAppStyle::GetBrush(TEXT("GraphEditor.EventGraph_16x"));
		}
		else
		{
			return FAppStyle::GetBrush(TEXT("GraphEditor.SubGraph_16x"));
		}
	}
	return nullptr;
}

FText SRigVMEditorGraphExplorer::GetGraphTooltip(const FString& InGraphPath) const
{
	FText Tooltip;
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();
	if (!Editor)
	{
		return Tooltip;
	}

	FRigVMClient* RigVMClient = Editor->GetRigVMBlueprint()->GetRigVMClient();
	if (const URigVMGraph* Graph = RigVMClient->GetModel(InGraphPath))
	{
		const URigVMEdGraphSchema* EdSchema = GetDefault<URigVMEdGraphSchema>();
		FGraphDisplayInfo DisplayInfo;
		UEdGraph* EdGraph = Editor->GetRigVMBlueprint()->GetEdGraph(Graph);
		EdSchema->GetGraphDisplayInformation(*EdGraph, DisplayInfo);

		Tooltip = DisplayInfo.Tooltip;
	}
	
	return Tooltip;
}

void SRigVMEditorGraphExplorer::OnGraphClicked(const FString& InGraphPath)
{
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();
	if (!Editor)
	{
		return;
	}

	FRigVMClient* RigVMClient = Editor->GetRigVMBlueprint()->GetRigVMClient();
	if (const URigVMGraph* Graph = RigVMClient->GetModel(InGraphPath))
	{
		const URigVMEdGraphSchema* EdSchema = GetDefault<URigVMEdGraphSchema>();
		if (UEdGraph* EdGraph = Editor->GetRigVMBlueprint()->GetEdGraph(Graph))
		{
			FGraphDisplayInfo DisplayInfo;
			const UEdGraphSchema* Schema = EdGraph->GetSchema();
			check(Schema != nullptr);
			Schema->GetGraphDisplayInformation(*EdGraph, DisplayInfo);
			TSharedRef<SKismetInspector> CurrentInspector = Editor->GetInspector();
			CurrentInspector->ShowDetailsForSingleObject(EdGraph, SKismetInspector::FShowDetailsOptions(DisplayInfo.PlainName));
		}
	}
}

void SRigVMEditorGraphExplorer::OnEventClicked(const FString& InEventPath)
{
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();
	if (!Editor)
	{
		return;
	}
	TSharedRef<SKismetInspector> CurrentInspector = Editor->GetInspector();
	CurrentInspector->ShowDetailsForObjects(TArray<UObject*>());
}

void SRigVMEditorGraphExplorer::OnGraphDoubleClicked(const FString& InGraphPath)
{
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();
	if (!Editor)
	{
		return;
	}

	FRigVMClient* RigVMClient = Editor->GetRigVMBlueprint()->GetRigVMClient();
	if (const URigVMGraph* Graph = RigVMClient->GetModel(InGraphPath))
	{
		const URigVMEdGraphSchema* EdSchema = GetDefault<URigVMEdGraphSchema>();
		if (UEdGraph* EdGraph = Editor->GetRigVMBlueprint()->GetEdGraph(Graph))
		{
			Editor->JumpToHyperlink(EdGraph);
		}
	}
}

void SRigVMEditorGraphExplorer::OnEventDoubleClicked(const FString& InEventPath)
{
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();
	if (!Editor)
	{
		return;
	}

	URigVMBlueprint* Blueprint = Editor->GetRigVMBlueprint();
	FRigVMClient* RigVMClient = Blueprint->GetRigVMClient();

	if(const URigVMNode* ModelNode = RigVMClient->FindNode(InEventPath))
	{
		Blueprint->OnRequestJumpToHyperlink().Execute(ModelNode);
	}
}

TSharedPtr<SWidget> SRigVMEditorGraphExplorer::OnContextMenuOpening()
{
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();
	if (!Editor.IsValid())
	{
		return TSharedPtr<SWidget>();
	}

	FMenuBuilder MenuBuilder(/*Close after selection*/true, Editor->GetToolkitCommands());

	TArray<FRigVMExplorerElementKey> Selection = TreeView->GetSelectedKeys();

	if (Selection.Num() == 1)
	{
		switch (Selection[0].Type)
		{
			case Section:
			{
				break;
			}
			case Graph:
			{
				MenuBuilder.BeginSection("BasicOperations");
				MenuBuilder.AddMenuEntry(FRigVMEditorGraphExplorerCommands::Get().OpenGraph);
				MenuBuilder.AddMenuEntry(FRigVMEditorGraphExplorerCommands::Get().OpenGraphInNewTab);
				MenuBuilder.AddMenuEntry(FGenericCommands::Get().Rename);
				// MenuBuilder.AddSubMenu(
				// 			LOCTEXT("FindReferences_Label", "Find References"),
				// 			LOCTEXT("FindReferences_Tooltip", "Options for finding references to class members"),
				// 			FNewMenuDelegate::CreateStatic(&FGraphEditorCommands::BuildFindReferencesMenu),
				// 			false,
				// 			FSlateIcon());
				MenuBuilder.AddMenuEntry(FGraphEditorCommands::Get().FindReferences);
				MenuBuilder.AddMenuEntry(FGenericCommands::Get().Cut);
				MenuBuilder.AddMenuEntry(FGenericCommands::Get().Copy);
				MenuBuilder.AddMenuEntry(FGenericCommands::Get().Duplicate);
				MenuBuilder.AddMenuEntry(FGenericCommands::Get().Delete);
				MenuBuilder.EndSection();
				break;
			}
			case Event:
			{
				return nullptr;
				break;
			}
		}
		
	}
	else
	{
		BuildAddNewMenu(MenuBuilder);
	}

	return MenuBuilder.MakeWidget();
}

void SRigVMEditorGraphExplorer::OnCopy()
{
}

bool SRigVMEditorGraphExplorer::CanCopy() const
{
	return false;
}

void SRigVMEditorGraphExplorer::OnCut()
{
}

bool SRigVMEditorGraphExplorer::CanCut() const
{
	return false;
}

void SRigVMEditorGraphExplorer::OnPasteGeneric()
{
}

bool SRigVMEditorGraphExplorer::CanPasteGeneric() const
{
	return false;
}

void SRigVMEditorGraphExplorer::OnToggleShowEmptySections()
{
	// FIXME: Move to preferences
	bShowEmptySections = !bShowEmptySections;

	Refresh();
}


bool SRigVMEditorGraphExplorer::IsShowingEmptySections() const
{
	return bShowEmptySections;
}


void SRigVMEditorGraphExplorer::OnOpenGraph(bool bOnNewTab)
{
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();

	if (Editor)
	{
		UEdGraph* GraphToOpen = nullptr;
		TArray<FRigVMExplorerElementKey> Selection = TreeView->GetSelectedKeys();
		if (Selection.Num() == 1 && Selection[0].Type == ERigVMExplorerElementType::Graph)
		{
			const URigVMEdGraphSchema* Schema = GetDefault<URigVMEdGraphSchema>();
			GraphToOpen = Editor->GetRigVMBlueprint()->GetEdGraph(Selection[0].Name);
		}

		if (GraphToOpen)
		{
			const FDocumentTracker::EOpenDocumentCause Cause =bOnNewTab
			? FDocumentTracker::ForceOpenNewDocument
			: FDocumentTracker::OpenNewDocument;
			
			Editor->OpenDocument(GraphToOpen, Cause);
		}
	}
}


bool SRigVMEditorGraphExplorer::CanOpenGraph()
{
	TArray<FRigVMExplorerElementKey> Selection = TreeView->GetSelectedKeys();
	return RigVMEditor.IsValid() && Selection.Num() == 1 && Selection[0].Type == ERigVMExplorerElementType::Graph;
}


void SRigVMEditorGraphExplorer::OnCreateGraph()
{
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();
	if (Editor)
	{
		Editor->NewDocument_OnClicked(FBlueprintEditor::CGT_NewEventGraph);
	}
}


bool SRigVMEditorGraphExplorer::CanCreateGraph()
{
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();
	if (Editor)
	{
		return Editor->InEditingMode();
	}

	return false;
}

void SRigVMEditorGraphExplorer::OnDeleteEntry()
{
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();

	if (Editor)
	{
		TArray<FRigVMExplorerElementKey> Selected = TreeView->GetSelectedKeys();
		const URigVMEdGraphSchema* Schema = GetDefault<URigVMEdGraphSchema>();
		for (const FRigVMExplorerElementKey& Key : Selected)
		{
			switch (Key.Type)
			{
				case ERigVMExplorerElementType::Graph:
				{
					if (UEdGraph* EdGraph = Editor->GetRigVMBlueprint()->GetEdGraph(Key.Name))
					{
						Schema->TryDeleteGraph(EdGraph);
					}
					break;
				}
			}
		}
	}

	Refresh();
}


bool SRigVMEditorGraphExplorer::CanDeleteEntry()
{
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();

	if (!Editor)
	{
		return false;
	}
	
	TArray<FRigVMExplorerElementKey> Selected = TreeView->GetSelectedKeys();
	for (const FRigVMExplorerElementKey& Key : Selected)
	{
		switch (Key.Type)
		{
			case ERigVMExplorerElementType::Section:
				{
					return false;
					break;
				}
			case ERigVMExplorerElementType::Graph:
				{
					break;
				}
			default:
				{
					return false;
				}
		}
	}
	
	return true;
}


void SRigVMEditorGraphExplorer::OnRenameEntry()
{
	TArray<FRigVMExplorerElementKey> Selection = TreeView->GetSelectedKeys();
	if (Selection.Num() != 1)
	{
		return;
	}

	TSharedPtr<FRigVMEditorGraphExplorerTreeElement> Element = TreeView->FindElement(Selection[0]);
	if (Element.IsValid())
	{
		Element->RequestRename();
	}
}


bool SRigVMEditorGraphExplorer::CanRenameEntry()
{
	return true;
}

bool SRigVMEditorGraphExplorer::OnRenameGraph(const FString& InOldPath, const FString& InNewPath)
{
	bool bResult = false;
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();

	if (Editor)
	{
		const URigVMEdGraphSchema* Schema = GetDefault<URigVMEdGraphSchema>();
		if (UEdGraph* EdGraph = Editor->GetRigVMBlueprint()->GetEdGraph(InOldPath))
		{
			bResult = Schema->TryRenameGraph(EdGraph, *InNewPath);
		}
	}

	Refresh();
	return bResult;
}

bool SRigVMEditorGraphExplorer::OnCanRenameGraph(const FString& InOldPath, const FString& InNewPath, FText& OutErrorMessage)
{
	bool bResult = false;
	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();

	if (Editor)
	{
		int32 Index = INDEX_NONE;
		FString Prefix, NewPath = InNewPath;
		if(InOldPath.FindLastChar(TEXT('|'), Index))
		{
			Prefix = InOldPath.Left(Index+1);
		}
		if (!Prefix.IsEmpty())
		{
			NewPath = FString::Printf(TEXT("%s%s"), *Prefix, *InNewPath);
		}
		if (Editor->GetRigVMBlueprint()->GetRigVMClient()->GetModel(NewPath))
		{
			OutErrorMessage = FText::FromString(TEXT("Name already in use."));
			bResult = false;
		}
		else
		{
			bResult = true;
		}
	}

	return bResult;
}

void SRigVMEditorGraphExplorer::OnFindReference(bool bSearchAllBlueprints)
{
	FString SearchTerm;

	if (!RigVMEditor.IsValid())
	{
		return;
	}

	TSharedPtr<FRigVMEditor> Editor = RigVMEditor.Pin();
	URigVMBlueprint* Blueprint = Editor->GetRigVMBlueprint();
	const URigVMEdGraphSchema* Schema = GetDefault<URigVMEdGraphSchema>();

	bool bUseQuotes = true;
	TArray<FRigVMExplorerElementKey> Selection = TreeView->GetSelectedKeys();
	if (Selection.Num() != 1)
	{
		return;
	}

	if (Selection[0].Type == ERigVMExplorerElementType::Graph)
	{
		bool bSearchTermGenerated = false;
		if (UEdGraph* EdGraph = Editor->GetRigVMBlueprint()->GetEdGraph(Selection[0].Name))
		{
			FGraphDisplayInfo DisplayInfo;
			Schema->GetGraphDisplayInformation(*EdGraph, DisplayInfo);
			SearchTerm = DisplayInfo.DisplayName.ToString();
		}
	}
	
	if (!SearchTerm.IsEmpty())
	{
		if (bUseQuotes)
		{
			SearchTerm = FString::Printf(TEXT("\"%s\""), *SearchTerm);
		}
		
		const bool bSetFindWithinBlueprint = !bSearchAllBlueprints;
		Editor->SummonSearchUI(bSetFindWithinBlueprint, SearchTerm);
	}
}

bool SRigVMEditorGraphExplorer::CanFindReference() const
{
	return true;
}

void SRigVMEditorGraphExplorer::HandleSelectionChanged(TSharedPtr<FRigVMEditorGraphExplorerTreeElement> Selection, ESelectInfo::Type SelectInfo)
{
	TreeView->RefreshTreeView();
}


#undef LOCTEXT_NAMESPACE
