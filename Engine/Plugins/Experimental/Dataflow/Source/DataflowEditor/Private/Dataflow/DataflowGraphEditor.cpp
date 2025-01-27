// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowGraphEditor.h"

#include "BoneDragDropOp.h"
#include "Dataflow/DataflowAssetEditUtils.h"
#include "Dataflow/DataflowEditor.h"
#include "Dataflow/DataflowEditorToolkit.h"
#include "Dataflow/DataflowEngine.h"
#include "Dataflow/DataflowSEditorInterface.h"
#include "Dataflow/DataflowSNodeFactories.h"
#include "Dataflow/DataflowSCommentNode.h"
#include "Dataflow/DataflowNodeParameters.h"
#include "Dataflow/DataflowXml.h"
#include "Dataflow/DataflowGraphSchemaAction.h"
#include "Dataflow/DataflowSelectionNodes.h"
#include "Dataflow/DataflowSubGraphNodes.h"
#include "Dataflow/DataflowSchema.h"
#include "Dataflow/DataflowSubGraph.h"
#include "HAL/PlatformApplicationMisc.h"
#include "ScopedTransaction.h"
#include "IStructureDetailsView.h"
#include "SGraphPanel.h"

#define LOCTEXT_NAMESPACE "DataflowGraphEditor"

TSharedPtr<FDataflowGraphEditorNodeFactory> SDataflowGraphEditor::NodeFactory;
TWeakPtr<SDataflowGraphEditor> SDataflowGraphEditor::SelectedGraphEditor;

void SDataflowGraphEditor::Construct(const FArguments& InArgs, UObject* InAssetOwner)
{
	check(InArgs._GraphToEdit);
	AssetOwner = InAssetOwner; // nullptr is valid
	EdGraphWeakPtr = InArgs._GraphToEdit;
	DetailsView = InArgs._DetailsView;
	EvaluateGraphCallback = InArgs._EvaluateGraph;
	OnDragDropEventCallback = InArgs._OnDragDropEvent;
	DataflowEditor = InArgs._DataflowEditor;

	FGraphAppearanceInfo AppearanceInfo;
	AppearanceInfo.CornerText = FText::FromString("Dataflow");

	FGraphEditorCommands::Register();
	if (!GraphEditorCommands.IsValid())
	{
		GraphEditorCommands = MakeShareable(new FUICommandList);
		{
			GraphEditorCommands->MapAction(
				FGenericCommands::Get().Delete,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::DeleteNode)
			);
			GraphEditorCommands->MapAction(
				FDataflowEditorCommands::Get().EvaluateNode,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::EvaluateNode)
			);
			GraphEditorCommands->MapAction(
				FGraphEditorCommands::Get().CreateComment,
				FExecuteAction::CreateRaw(this, &SDataflowGraphEditor::CreateComment)
			);
			GraphEditorCommands->MapAction(
				FGraphEditorCommands::Get().AlignNodesTop,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::AlignTop)
			);
			GraphEditorCommands->MapAction(
				FGraphEditorCommands::Get().AlignNodesMiddle,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::AlignMiddle)
			);
			GraphEditorCommands->MapAction(
				FGraphEditorCommands::Get().AlignNodesBottom,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::AlignBottom)
			);
			GraphEditorCommands->MapAction(
				FGraphEditorCommands::Get().AlignNodesLeft,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::AlignLeft)
			);
			GraphEditorCommands->MapAction(
				FGraphEditorCommands::Get().AlignNodesCenter,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::AlignCenter)
			);
			GraphEditorCommands->MapAction(
				FGraphEditorCommands::Get().AlignNodesRight,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::AlignRight)
			);
			GraphEditorCommands->MapAction(
				FGraphEditorCommands::Get().StraightenConnections,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::StraightenConnections)
			);
			GraphEditorCommands->MapAction(
				FGraphEditorCommands::Get().DistributeNodesHorizontally,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::DistributeHorizontally)
			);
			GraphEditorCommands->MapAction(
				FGraphEditorCommands::Get().DistributeNodesVertically,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::DistributeVertically)
			);
			GraphEditorCommands->MapAction(
				FDataflowEditorCommands::Get().ToggleEnabledState,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::ToggleEnabledState)
			);
			GraphEditorCommands->MapAction(
				FDataflowEditorCommands::Get().AddOptionPin,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::OnAddOptionPin),
				FCanExecuteAction::CreateSP(this, &SDataflowGraphEditor::CanAddOptionPin)
			);
			GraphEditorCommands->MapAction(
				FDataflowEditorCommands::Get().RemoveOptionPin,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::OnRemoveOptionPin),
				FCanExecuteAction::CreateSP(this, &SDataflowGraphEditor::CanRemoveOptionPin)
			);
			GraphEditorCommands->MapAction(
				FGenericCommands::Get().Duplicate,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::DuplicateSelectedNodes)
			);
			GraphEditorCommands->MapAction(
				FDataflowEditorCommands::Get().ZoomToFitGraph,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::ZoomToFitGraph)
			);
			GraphEditorCommands->MapAction(
				FGraphEditorCommands::Get().ShowAllPins,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::SetPinVisibility, SGraphEditor::Pin_Show),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SDataflowGraphEditor::GetPinVisibility, SGraphEditor::Pin_Show)
			);
			GraphEditorCommands->MapAction(
				FGraphEditorCommands::Get().HideNoConnectionPins,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::SetPinVisibility, SGraphEditor::Pin_HideNoConnection),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SDataflowGraphEditor::GetPinVisibility, SGraphEditor::Pin_HideNoConnection)
			);
			GraphEditorCommands->MapAction(
				FGraphEditorCommands::Get().HideNoConnectionNoDefaultPins,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::SetPinVisibility, SGraphEditor::Pin_HideNoConnectionNoDefault),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SDataflowGraphEditor::GetPinVisibility, SGraphEditor::Pin_HideNoConnectionNoDefault)
			);
			GraphEditorCommands->MapAction(
				FGenericCommands::Get().Copy,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::CopySelectedNodes)
			);
			GraphEditorCommands->MapAction(
				FGenericCommands::Get().Cut,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::CutSelectedNodes)
			);
			GraphEditorCommands->MapAction(
				FGenericCommands::Get().Paste,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::PasteSelectedNodes)
			);
			GraphEditorCommands->MapAction(
				FGenericCommands::Get().Rename,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::RenameNode),
				FCanExecuteAction::CreateSP(this, &SDataflowGraphEditor::CanRenameNode)
			);
			GraphEditorCommands->MapAction(
				FDataflowEditorCommands::Get().AddNewVariable,
				FExecuteAction::CreateSP(this, &SDataflowGraphEditor::AddNewVariable)
			);
			GraphEditorCommands->MapAction(
					FDataflowEditorCommands::Get().AddNewSubGraph,
					FExecuteAction::CreateSP(this, &SDataflowGraphEditor::AddNewSubGraph)
			);
		}
	}


	SGraphEditor::FArguments Arguments;
	Arguments._AdditionalCommands = GraphEditorCommands;
	Arguments._Appearance = AppearanceInfo;
	Arguments._GraphToEdit = InArgs._GraphToEdit;
	Arguments._GraphEvents = InArgs._GraphEvents;

	ensureMsgf(!Arguments._GraphEvents.OnSelectionChanged.IsBound(), TEXT("DataflowGraphEditor::OnSelectionChanged rebound during construction."));
	Arguments._GraphEvents.OnSelectionChanged = SGraphEditor::FOnSelectionChanged::CreateSP(this, &SDataflowGraphEditor::OnSelectedNodesChanged);

	SGraphEditor::Construct(Arguments);

	SetNodeFactory( MakeShared<FDataflowGraphNodeFactory>(this) );

	InitGraphEditorMessageBar();

	// Take the existing graph panel widget and add it to a new SOverlay so we can place the message bar over top of it
	if (ChildSlot.Num() > 0)
	{
		TSharedRef<SWidget> ChildWidget = ChildSlot.GetChildAt(0);

		this->ChildSlot
		[
			SNew(SOverlay)
				+ SOverlay::Slot()
				[
					ChildWidget
				]
				+ SOverlay::Slot()
				[
					MessageBar.ToSharedRef()
				]
		];
	}
}

SDataflowGraphEditor::~SDataflowGraphEditor()
{
	if (IConsoleVariable* const ConsoleVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Dataflow.EnableGraphEval")))
	{
		ConsoleVar->OnChangedDelegate().Remove(CVarChangedDelegateHandle);
	}
}

TSharedPtr<UE::Dataflow::FContext> SDataflowGraphEditor::GetDataflowContext() const
{
	if (DataflowEditor)
	{
		if (DataflowEditor->GetEditorContent())
		{
			return DataflowEditor->GetEditorContent()->GetDataflowContext();
		}
	}
	return TSharedPtr<UE::Dataflow::FContext>();
}

UDataflow* SDataflowGraphEditor::GetDataflowAsset() const
{
	if (TStrongObjectPtr<UEdGraph> EdGraph = EdGraphWeakPtr.Pin())
	{
		return UDataflow::GetDataflowAssetFromEdGraph(EdGraph.Get());
	}
	return nullptr;
}

void SDataflowGraphEditor::OnRenderToggleChanged() const
{
	// need to refresh the UI by refreshing the selection
	FGraphPanelSelectionSet SelectionSet = GetSelectedNodes();
	GetGraphPanel()->SelectionManager.SetSelectionSet(SelectionSet);
}

void SDataflowGraphEditor::EvaluateNode()
{
	UE_LOG(LogChaosDataflow, VeryVerbose, TEXT("SDataflowGraphEditor::EvaluateNode(): Nodes [%s]"),
		*FString::JoinBy(GetSelectedNodes().Array(), TEXT(", "), [](const UObject* SelectedNode)
			{
				return Cast<UDataflowEdNode>(SelectedNode) && Cast<UDataflowEdNode>(SelectedNode)->GetDataflowNode() ? 
					Cast<UDataflowEdNode>(SelectedNode)->GetDataflowNode()->GetName().ToString() : FString();
			}));

	using namespace UE::Dataflow;

	TOptional<FContextThreaded> DefaultContext(EvaluateGraphCallback ? TOptional<FContextThreaded>() : TOptional<FContextThreaded>(FContextThreaded()));

	for (UObject* Node : GetSelectedNodes())
	{
		if (UDataflowEdNode* const EdNode = Cast<UDataflowEdNode>(Node))
		{
			if (const TSharedPtr<FGraph> DataflowGraph = EdNode->GetDataflowGraph())
			{
				if (const TSharedPtr<FDataflowNode> DataflowNode = DataflowGraph->FindBaseNode(EdNode->GetDataflowNodeGuid()))
				{
					if (DataflowNode->IsActive())
					{
						DataflowNode->Invalidate();  // Force evaluation

						if (EvaluateGraphCallback)
						{
							EvaluateGraphCallback(DataflowNode.Get(), nullptr);  // Evaluation processes all outputs when passing a null Output
						}
						else
						{
							check(DefaultContext);
							DefaultContext->Evaluate(DataflowNode.Get(), nullptr);
						}
					}
				}
			}
		}
	}
}

void SDataflowGraphEditor::DeleteNode()
{
	if (TStrongObjectPtr<UEdGraph> EdGraph = EdGraphWeakPtr.Pin())
	{
		if (DetailsView)
		{
			DetailsView->SetStructureData(nullptr);
		}

		const FGraphPanelSelectionSet& SelectedNodes = GetSelectedNodes();
		if (SelectedNodes.Num() > 0)
		{
			if (UDataflow* Dataflow = UDataflow::GetDataflowAssetFromEdGraph(EdGraph.Get()))
			{
				const FScopedTransaction Transaction(LOCTEXT("DeleteSelectedNodes", "Delete selected nodes"));

				Dataflow->Modify();
				EdGraph->Modify();

				for (FGraphPanelSelectionSet::TConstIterator It(SelectedNodes); It; ++It)
				{
					(*It)->Modify();
				}

				FDataflowEditorCommands::DeleteNodes(EdGraph.Get(), SelectedNodes);

				OnNodeDeletedMulticast.Broadcast(SelectedNodes);
			}
		}
	}
}

void SDataflowGraphEditor::RenameNode()
{
	if (TStrongObjectPtr<UEdGraph> EdGraph = EdGraphWeakPtr.Pin())
	{
		const TSharedPtr<SDataflowGraphEditor>& DataflowGraphEditor = SharedThis(this);
		const FGraphPanelSelectionSet& SelectedNodes = GetSelectedNodes();

		if (SelectedNodes.Num() == 1)
		{
			if (CanRenameNode())
			{
				if (UDataflowEdNode* SelectedNode = Cast<UDataflowEdNode>(*SelectedNodes.CreateConstIterator()))
				{
					FDataflowEditorCommands::RenameNode(DataflowGraphEditor, SelectedNode);
				}
				else if (UEdGraphNode_Comment* SelectedCommentNode = Cast<UEdGraphNode_Comment>(*SelectedNodes.CreateConstIterator()))
				{
					FDataflowEditorCommands::RenameNode(DataflowGraphEditor, SelectedCommentNode);
				}
			}
		}
	}
}

bool SDataflowGraphEditor::CanRenameNode() const
{
	const FGraphPanelSelectionSet SelectedNodes = GetSelectedNodes();
	if (SelectedNodes.Num() == 1)
	{
		if (UDataflowEdNode* SelectedNode = Cast<UDataflowEdNode>(*SelectedNodes.CreateConstIterator()))
		{
			return SelectedNode->bCanRenameNode;
		}
		else if (UEdGraphNode_Comment* SelectedCommentNode = Cast<UEdGraphNode_Comment>(*SelectedNodes.CreateConstIterator()))
		{
			return SelectedCommentNode->bCanRenameNode;
		}
	}

	return false;
}

void SDataflowGraphEditor::AddNewVariable() const
{
	if (UDataflow* DataflowAsset = GetDataflowAsset())
	{
		UE::Dataflow::FEditAssetUtils::AddNewVariable(DataflowAsset);
	}
}

void SDataflowGraphEditor::AddNewSubGraph() const
{
	if (UDataflow* DataflowAsset = GetDataflowAsset())
	{
		const FName NewSubGraphName = UE::Dataflow::FEditAssetUtils::AddNewSubGraph(DataflowAsset);
		if (UDataflowSubGraph* SubGraph = DataflowAsset->FindSubGraphByName(NewSubGraphName))
		{
			static const FName InputNodeName = "Input";
			static const FVector2D InputNodePos { -100, 0 };
			UE::Dataflow::FEditAssetUtils::AddNewNode(SubGraph, InputNodePos, InputNodeName, FDataflowSubGraphInputNode::StaticType(), nullptr);

			static const FName OutputNodeName = "Output";
			static const FVector2D OutputNodePos{ +100, 0 };
			UE::Dataflow::FEditAssetUtils::AddNewNode(SubGraph, OutputNodePos, OutputNodeName, FDataflowSubGraphOutputNode::StaticType(), nullptr);
		}
	}
}

void SDataflowGraphEditor::OnSelectedNodesChanged(const TSet<UObject*>& NewSelection)
{
	// Set the currently selected graph editor before running any callback
	ensureMsgf(!SelectedGraphEditor.IsValid(), TEXT("Two different editors cannot have their selection changed at once."));
	SelectedGraphEditor = StaticCastSharedRef<SDataflowGraphEditor>(AsShared()).ToWeakPtr();

	OnSelectionChangedMulticast.Broadcast(NewSelection);

	if (DetailsView)
	{
		if (UDataflow* DataflowAsset = GetDataflowAsset())
		{
			auto AsObjectPointers = [](const TSet<UObject*>& Set) {
				TSet<TObjectPtr<UObject> > Objs; for (UObject* Elem : Set) Objs.Add(Elem);
				return Objs;
				};

			FDataflowEditorCommands::OnSelectedNodesChanged(DetailsView, AssetOwner.Get(), DataflowAsset, AsObjectPointers(NewSelection));
		}
	}

	// Clear the current selected editor
	SelectedGraphEditor.Reset();
}

FReply SDataflowGraphEditor::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::LeftControl)
	{
		LeftControlKeyDown = true;
	}
	if (InKeyEvent.GetKey() == EKeys::RightControl)
	{
		RightControlKeyDown = true;
	}
	if (InKeyEvent.GetKey() == EKeys::LeftAlt)
	{
		LeftAltKeyDown = true;
	}
	if (InKeyEvent.GetKey() == EKeys::RightAlt)
	{
		RightAltKeyDown = true;
	}
	if (InKeyEvent.GetKey() == EKeys::V)
	{
		VKeyDown = true;
	}
	return SGraphEditor::OnKeyUp(MyGeometry, InKeyEvent);
}

bool SDataflowGraphEditor::IsControlDown() const
{
	return LeftControlKeyDown || RightControlKeyDown;
}

bool SDataflowGraphEditor::IsAltDown() const
{
	return LeftAltKeyDown || RightAltKeyDown;
}




FReply SDataflowGraphEditor::OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	// process paste
	if ( (VKeyDown && LeftControlKeyDown) || (VKeyDown && RightControlKeyDown) )
	{
		if (InKeyEvent.GetKey() == EKeys::LeftControl
			|| InKeyEvent.GetKey() == EKeys::RightControl
			|| InKeyEvent.GetKey() == EKeys::V)
		{
			FString XmlBuffer;
			FPlatformApplicationMisc::ClipboardPaste(XmlBuffer);
			FDataflowXmlRead Xml(this); 
			if (Xml.LoadFromBuffer(XmlBuffer))
			{
				Xml.ParseXmlFile();
			}
		}
	}

	if (InKeyEvent.GetKey() == EKeys::LeftControl)
	{
		LeftControlKeyDown = false;
	}
	if (InKeyEvent.GetKey() == EKeys::RightControl)
	{
		RightControlKeyDown = false;
	}
	if (InKeyEvent.GetKey() == EKeys::LeftAlt)
	{
		LeftAltKeyDown = false;
	}
	if (InKeyEvent.GetKey() == EKeys::RightAlt)
	{
		RightAltKeyDown = false;
	}
	if (InKeyEvent.GetKey() == EKeys::V)
	{
		VKeyDown = false;
	}
	if (InKeyEvent.GetKey() == EKeys::LeftControl)
	{
		return FReply::Unhandled();
	}
	return SGraphEditor::OnKeyUp(MyGeometry, InKeyEvent);
}


FReply SDataflowGraphEditor::OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	if (TSharedPtr<FBoneDragDropOp> SchemeDragDropOp = DragDropEvent.GetOperationAs<FBoneDragDropOp>())
	{
		return FReply::Handled();
	}
	return FReply::Unhandled();
}


FReply SDataflowGraphEditor::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	if (TSharedPtr<FBoneDragDropOp> SchemeDragDropOp = DragDropEvent.GetOperationAs<FBoneDragDropOp>())
	{
		if (OnDragDropEventCallback)
		{
			OnDragDropEventCallback(MyGeometry,DragDropEvent);
		}
	}
	return SGraphEditor::OnDrop(MyGeometry, DragDropEvent);
}

/*
void SDataflowGraphEditor::OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{

	TSharedPtr<FGraphSchemaActionDragDropAction> SchemeDragDropOp = DragDropEvent.GetOperationAs<FGraphSchemaActionDragDropAction>();
	{
	//	FDataprepSchemaActionContext ActionContext;
	//	ActionContext.DataprepActionPtr = StepData->DataprepActionPtr;
	//	ActionContext.DataprepActionStepPtr = StepData->DataprepActionStepPtr;
	//	ActionContext.StepIndex = StepData->StepIndex;
	//	DataprepDragDropOp->SetHoveredDataprepActionContext(ActionContext);
	}
	UE_LOG(SDataflowGraphEditorLog, All, TEXT("SDataflowGraphEditor::OnDragEnter"));

}
void SDataflowGraphEditor::OnDragLeave(const FDragDropEvent& DragDropEvent)
{
	TSharedPtr<FGraphSchemaActionDragDropAction> SchemeDragDropOp = DragDropEvent.GetOperationAs<FGraphSchemaActionDragDropAction>();
	{
		// DataflowDragDropOp->SetHoveredDataprepActionContext(TOptional<FDataprepSchemaActionContext>());
	}
	UE_LOG(SDataflowGraphEditorLog, All, TEXT("SDataflowGraphEditor::OnDragLeave"));
}
*/

void SDataflowGraphEditor::CreateComment()
{
	if (TStrongObjectPtr<UEdGraph> EdGraph = EdGraphWeakPtr.Pin())
	{
		const TSharedPtr<SGraphEditor>& InGraphEditor = SharedThis(GetGraphEditor());

		TSharedPtr<FAssetSchemaAction_Dataflow_CreateCommentNode_DataflowEdNode> CommentAction = FAssetSchemaAction_Dataflow_CreateCommentNode_DataflowEdNode::CreateAction(EdGraph.Get(), InGraphEditor);
		CommentAction->PerformAction(EdGraph.Get(), nullptr, GetGraphEditor()->GetPasteLocation(), false);
	}
}

void SDataflowGraphEditor::CreateVertexSelectionNode(const FString & InArray)
{
	if (TStrongObjectPtr<UEdGraph> EdGraph = EdGraphWeakPtr.Pin())
	{
		const TSharedPtr<SGraphEditor>& InGraphEditor = SharedThis(GetGraphEditor());

		if (TSharedPtr<FAssetSchemaAction_Dataflow_CreateNode_DataflowEdNode> NodeAction = FAssetSchemaAction_Dataflow_CreateNode_DataflowEdNode::CreateAction(EdGraph.Get(), "FSelectionSetDataflowNode"))
		{
			if (UEdGraphNode* NewEdNode = NodeAction->PerformAction(EdGraph.Get(), nullptr, GetGraphEditor()->GetPasteLocation(), false))
			{
				if (UDataflow* DataflowAsset = UDataflow::GetDataflowAssetFromEdGraph(EdGraph.Get()))
				{
					FDataflowAssetEdit Edit = DataflowAsset->EditDataflow();
					if (UE::Dataflow::FGraph* DataflowGraph = Edit.GetGraph())
					{
						if (TSharedPtr<FDataflowNode> Node = DataflowGraph->FindBaseNode(((UDataflowEdNode*)NewEdNode)->DataflowNodeGuid))
						{
							if (FSelectionSetDataflowNode* SelectionNode = Node->AsType<FSelectionSetDataflowNode>())
							{
								SelectionNode->Indices = InArray;
							}
						}
					}
				}
			}
		}
	}
}

void SDataflowGraphEditor::AlignTop()
{
	GetGraphEditor()->OnAlignTop();
}

void SDataflowGraphEditor::AlignMiddle()
{
	GetGraphEditor()->OnAlignMiddle();
}

void SDataflowGraphEditor::AlignBottom()
{
	GetGraphEditor()->OnAlignBottom();
}

void SDataflowGraphEditor::AlignLeft()
{
	GetGraphEditor()->OnAlignLeft();
}

void SDataflowGraphEditor::AlignCenter()
{
	GetGraphEditor()->OnAlignCenter();
}

void SDataflowGraphEditor::AlignRight()
{
	GetGraphEditor()->OnAlignRight();
}

void SDataflowGraphEditor::StraightenConnections()
{
	GetGraphEditor()->OnStraightenConnections();
}

void SDataflowGraphEditor::DistributeHorizontally()
{
	GetGraphEditor()->OnDistributeNodesH();
}

void SDataflowGraphEditor::DistributeVertically()
{
	GetGraphEditor()->OnDistributeNodesV();
}

void SDataflowGraphEditor::ToggleEnabledState()
{
	if (UDataflow* DataflowAsset = GetDataflowAsset())
	{
		FDataflowEditorCommands::ToggleEnabledState(DataflowAsset);
	}
}

void SDataflowGraphEditor::OnAddOptionPin()
{
	if (TStrongObjectPtr<UEdGraph> EdGraph = EdGraphWeakPtr.Pin())
	{
		if (UDataflow* DataflowAsset = UDataflow::GetDataflowAssetFromEdGraph(EdGraph.Get()))
		{
			FDataflowAssetEdit Edit = DataflowAsset->EditDataflow();
			if (UE::Dataflow::FGraph* const DataflowGraph = Edit.GetGraph())
			{
				const FGraphPanelSelectionSet& SelectedNodes = GetSelectedNodes();

				// Iterate over all nodes, and add the pin
				for (FGraphPanelSelectionSet::TConstIterator It(SelectedNodes); It; ++It)
				{
					UDataflowEdNode* const EdNode = CastChecked<UDataflowEdNode>(*It);

					if (const TSharedPtr<FDataflowNode> Node = DataflowGraph->FindBaseNode(EdNode->DataflowNodeGuid))
					{
						if (Node->CanAddPin())
						{
							const FScopedTransaction Transaction(LOCTEXT("AddOptionPin", "Add Option Pin"));
							DataflowAsset->Modify();
							EdGraph->Modify();
							EdNode->Modify();

							EdNode->AddOptionPin();

							const UDataflowSchema* const Schema = CastChecked<UDataflowSchema>(EdGraph->GetSchema());
							Schema->ReconstructNode(*EdNode);
						}
					}
				}
			}
		}
	}
}

bool SDataflowGraphEditor::CanAddOptionPin() const
{
	bool bCanAddOptionPin = false;

	if (TStrongObjectPtr<UEdGraph> EdGraph = EdGraphWeakPtr.Pin())
	{
		if (UDataflow* DataflowAsset = UDataflow::GetDataflowAssetFromEdGraph(EdGraph.Get()))
		{
			if (const UE::Dataflow::FGraph* const DataflowGraph = DataflowAsset->GetDataflow().Get())
			{
				const FGraphPanelSelectionSet& SelectedNodes = GetSelectedNodes();

				// Iterate over all nodes, and add the pin
				for (FGraphPanelSelectionSet::TConstIterator It(SelectedNodes); It; ++It)
				{
					if (const UDataflowEdNode* const EdNode = Cast<UDataflowEdNode>(*It))
					{
						if (const TSharedPtr<const FDataflowNode> Node = DataflowGraph->FindBaseNode(EdNode->DataflowNodeGuid))
						{
							bCanAddOptionPin = Node->CanAddPin();
						}
						else
						{
							bCanAddOptionPin = false;
						}

						if (!bCanAddOptionPin)
						{
							break;  // One bad node is good enough to return false
						}
					}
				}
			}
		}
	}

	return bCanAddOptionPin;
}

void SDataflowGraphEditor::OnRemoveOptionPin()
{
	if (TStrongObjectPtr<UEdGraph> EdGraph = EdGraphWeakPtr.Pin())
	{
		if (UDataflow* DataflowAsset = UDataflow::GetDataflowAssetFromEdGraph(EdGraph.Get()))
		{
			FDataflowAssetEdit Edit = DataflowAsset->EditDataflow();
			if (UE::Dataflow::FGraph* const DataflowGraph = Edit.GetGraph())
			{
				const FGraphPanelSelectionSet& SelectedNodes = GetSelectedNodes();

				// Iterate over all nodes, and remove a pin
				for (FGraphPanelSelectionSet::TConstIterator It(SelectedNodes); It; ++It)
				{
					UDataflowEdNode* const EdNode = CastChecked<UDataflowEdNode>(*It);

					if (const TSharedPtr<FDataflowNode> Node = DataflowGraph->FindBaseNode(EdNode->DataflowNodeGuid))
					{
						if (Node->CanRemovePin())
						{
							const FScopedTransaction Transaction(LOCTEXT("RemoveOptionPin", "Remove Option Pin"));
							DataflowAsset->Modify();
							EdGraph->Modify();
							EdNode->Modify();

							EdNode->RemoveOptionPin();

							const UDataflowSchema* const Schema = CastChecked<UDataflowSchema>(EdGraph->GetSchema());
							Schema->ReconstructNode(*EdNode);
						}
					}
				}
			}
		}
	}
}

bool SDataflowGraphEditor::CanRemoveOptionPin() const
{
	bool bCanRemoveOptionPin = false;

	if (TStrongObjectPtr<UEdGraph> EdGraph = EdGraphWeakPtr.Pin())
	{
		if (UDataflow* DataflowAsset = UDataflow::GetDataflowAssetFromEdGraph(EdGraph.Get()))
		{
			if (const UE::Dataflow::FGraph* const DataflowGraph = DataflowAsset->GetDataflow().Get())
			{
				const FGraphPanelSelectionSet& SelectedNodes = GetSelectedNodes();

				// Iterate over all nodes, and add the pin
				for (FGraphPanelSelectionSet::TConstIterator It(SelectedNodes); It; ++It)
				{
					if (const UDataflowEdNode* const EdNode = Cast<UDataflowEdNode>(*It))
					{
						if (const TSharedPtr<const FDataflowNode> Node = DataflowGraph->FindBaseNode(EdNode->DataflowNodeGuid))
						{
							bCanRemoveOptionPin = Node->CanRemovePin();
						}
						else
						{
							bCanRemoveOptionPin = false;
						}

						if (!bCanRemoveOptionPin)
						{
							break;  // One bad node is good enough to return false
						}
					}
				}
			}
		}
	}

	return bCanRemoveOptionPin;
}

void SDataflowGraphEditor::DuplicateSelectedNodes()
{
	if (TStrongObjectPtr<UEdGraph> EdGraph = EdGraphWeakPtr.Pin())
	{
		const TSharedPtr<SDataflowGraphEditor>& DataflowGraphEditor = SharedThis(this);
		const FGraphPanelSelectionSet& SelectedNodes = GetSelectedNodes();

		if (SelectedNodes.Num() > 0)
		{
			FDataflowEditorCommands::DuplicateNodes(EdGraph.Get(), DataflowGraphEditor, SelectedNodes);
		}
	}
}

void SDataflowGraphEditor::ZoomToFitGraph()
{
	constexpr bool bOnlySelection = true;	// This will focus on the selected nodes, if any. If no nodes are selected, it will focus the whole graph.
	ZoomToFit(bOnlySelection);
}

bool SDataflowGraphEditor::GetPinVisibility(SGraphEditor::EPinVisibility PinVisibility) const
{
	if (const SGraphPanel* GraphPanel = GetGraphPanel())
	{
		return GraphPanel->GetPinVisibility() == PinVisibility;
	}
	return false;
}

void SDataflowGraphEditor::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(EdGraphWeakPtr);
	Collector.AddReferencedObject(AssetOwner);
}

void SDataflowGraphEditor::CopySelectedNodes()
{
	if (TStrongObjectPtr<UEdGraph> EdGraph = EdGraphWeakPtr.Pin())
	{
		const TSharedPtr<SDataflowGraphEditor>& DataflowGraphEditor = SharedThis(this);
		const FGraphPanelSelectionSet& SelectedNodes = GetSelectedNodes();

		if (SelectedNodes.Num() > 0)
		{
			FDataflowEditorCommands::CopyNodes(EdGraph.Get(), DataflowGraphEditor, SelectedNodes);
		}
	}
}

void SDataflowGraphEditor::CutSelectedNodes()
{
	if (TStrongObjectPtr<UEdGraph> EdGraph = EdGraphWeakPtr.Pin())
	{
		const TSharedPtr<SDataflowGraphEditor>& DataflowGraphEditor = SharedThis(this);
		const FGraphPanelSelectionSet& SelectedNodes = GetSelectedNodes();

		if (SelectedNodes.Num() > 0)
		{
			FDataflowEditorCommands::CopyNodes(EdGraph.Get(), DataflowGraphEditor, SelectedNodes);

			FDataflowEditorCommands::DeleteNodes(EdGraph.Get(), SelectedNodes);
		}
	}
}

void SDataflowGraphEditor::PasteSelectedNodes()
{
	if (TStrongObjectPtr<UEdGraph> EdGraph = EdGraphWeakPtr.Pin())
	{
		const TSharedPtr<SDataflowGraphEditor>& DataflowGraphEditor = SharedThis(this);

		FDataflowEditorCommands::PasteNodes(EdGraph.Get(), DataflowGraphEditor);
	}
}

void SDataflowGraphEditor::InitGraphEditorMessageBar()
{
	SAssignNew(MessageBar, SHorizontalBox)
		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Bottom)
		.FillWidth(1.0f)
		.Padding(FMargin(0.0f, 0.0f, 0.f, 15.f))
		[
			SNew(SBorder)
				.BorderImage(FCoreStyle::Get().GetBrush(TEXT("BlackBrush")))
				.BorderBackgroundColor(FLinearColor::Red)
				.Padding(FMargin(20.f, 5.0f, 20.f, 5.0f))
				[
					SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.VAlign(VAlign_Center)
						.Padding(FMargin(0.f, 0.f, 0.f, 0.f))
						.FillWidth(1.0f)
						[
							SNew(STextBlock)
								.Text(this, &SDataflowGraphEditor::GetGraphEditorOverlayText)
								.Font(FCoreStyle::GetDefaultFontStyle("Bold", 14))
						]
				]
		];

	auto UpdateGraphForEvalEnabled = [this](bool bGraphEvalEnabled)
	{
		if (EdGraphObj)
		{
			for (UEdGraphNode* const Node : EdGraphObj->Nodes)
			{
				Node->SetForceDisplayAsDisabled(!bGraphEvalEnabled);
			}
		}

		if (MessageBar)
		{
			MessageBar->SetVisibility(bGraphEvalEnabled ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible);
		}
		MessageBarText = bGraphEvalEnabled ? FText() : LOCTEXT("DataflowGraphEditorOverlayTextPaused", "GRAPH EVALUATION PAUSED");
	};

	IConsoleVariable* const ConsoleVar = IConsoleManager::Get().FindConsoleVariable(TEXT("p.Dataflow.EnableGraphEval"));
	const bool bDataflowEnableGraphEval = ConsoleVar ? ConsoleVar->GetBool() : true;
	UpdateGraphForEvalEnabled(bDataflowEnableGraphEval);

	if (ConsoleVar)
	{
		CVarChangedDelegateHandle = ConsoleVar->OnChangedDelegate().AddLambda([this, UpdateGraphForEvalEnabled](IConsoleVariable* Var)
		{
			const bool bEvalEnabled = Var->GetBool();
			UpdateGraphForEvalEnabled(bEvalEnabled);
		});
	}
}

FText SDataflowGraphEditor::GetGraphEditorOverlayText() const
{
	return MessageBarText;
}

#undef LOCTEXT_NAMESPACE
