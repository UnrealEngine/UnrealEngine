// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowGraphSchemaAction.h"

#include "Dataflow/DataflowAssetEditUtils.h"
#include "Dataflow/DataflowInstance.h"
#include "Dataflow/DataflowObject.h"
#include "Dataflow/DataflowSNode.h"
#include "Dataflow/DataflowAssetEditUtils.h"
#include "Dataflow/DataflowVariableNodes.h"
#include "EdGraph/EdGraphSchema.h"
#include "PropertyBagDetails.h"
#include "StructUtils/PropertyBag.h"


#define LOCTEXT_NAMESPACE "DataflowGraphSchemaAction"

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<FAssetSchemaAction_Dataflow_CreateNode_DataflowEdNode> FAssetSchemaAction_Dataflow_CreateNode_DataflowEdNode::CreateAction(const UEdGraph* ParentGraph, const FName& InNodeTypeName, const FName& InOverrideNodeName)
{
	if (const UDataflow* Dataflow = Cast<UDataflow>(ParentGraph))
	{
		if (UE::Dataflow::FNodeFactory* Factory = UE::Dataflow::FNodeFactory::GetInstance())
		{
			const UE::Dataflow::FFactoryParameters& Param = Factory->GetParameters(InNodeTypeName);
			if (Param.IsValid())
			{
				const bool bIsSimulationNode = Param.Tags.Contains(UDataflow::SimulationTag);
				const bool bIsSimulationGraph = (Dataflow->Type == EDataflowType::Simulation);

				if ((bIsSimulationGraph && bIsSimulationNode) || (!bIsSimulationGraph && !bIsSimulationNode))
				{
					const FText ToolTip = FText::FromString(Param.ToolTip.IsEmpty() ? FString("Add a Dataflow node.") : Param.ToolTip);
					FText NodeName = FText::FromString(Param.DisplayName.ToString());
					if (!InOverrideNodeName.IsNone())
					{
						NodeName = FText::FromName(InOverrideNodeName);
					}

					const FText Category = FText::FromString(Param.Category.ToString().IsEmpty() ? FString("Dataflow") : Param.Category.ToString());
					const FText Tags = FText::FromString(Param.Tags);
					TSharedPtr<FAssetSchemaAction_Dataflow_CreateNode_DataflowEdNode> NewNodeAction(
						new FAssetSchemaAction_Dataflow_CreateNode_DataflowEdNode(InNodeTypeName, Category, NodeName, ToolTip, Tags));
					return NewNodeAction;
				}
			}
		}
	}
	return TSharedPtr<FAssetSchemaAction_Dataflow_CreateNode_DataflowEdNode>(nullptr);
}

UEdGraphNode* FAssetSchemaAction_Dataflow_CreateNode_DataflowEdNode::PerformAction(class UEdGraph* ParentGraph, UEdGraphPin* FromPin, const FVector2D Location, bool bSelectNewNode)
{
	// by default use the type name 
	const FString NodeBaseName = GetMenuDescription().ToString();
	UEdGraphNode* NewNode = UE::Dataflow::FEditAssetUtils::AddNewNode(ParentGraph, Location, FName(NodeBaseName), NodeTypeName, FromPin);

	if (NewNode && bSelectNewNode)
	{
		ParentGraph->SelectNodeSet({ NewNode },  /*bFromUI*/true);
	}
	return NewNode;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FEdGraphSchemaAction_DataflowVariable::FEdGraphSchemaAction_DataflowVariable()
	: FEdGraphSchemaAction()
{}

FEdGraphSchemaAction_DataflowVariable::FEdGraphSchemaAction_DataflowVariable(IDataflowInstanceInterface* InDataflowInstanceInterface, const FPropertyBagPropertyDesc& PropertyDesc)
	: FEdGraphSchemaAction(
		FText::FromString(CategoryFromFullName(PropertyDesc.Name)),
		LOCTEXT("Description", "Description"),
		LOCTEXT("Tooltip", "Tooltip"),
		/*InGrouping*/0,
		/*Keywords*/FText::GetEmpty(),
		(int32)UE::Dataflow::ESchemaActionSectionID::VARIABLES)
	, FullVariableName(PropertyDesc.Name)
	, VariableName(NameFromFullName(PropertyDesc.Name))
	, VariableCategory(CategoryFromFullName(PropertyDesc.Name))
	, VariableType(UE::StructUtils::GetPropertyDescAsPin(PropertyDesc))
	, DataflowInstanceInterface(InDataflowInstanceInterface)
{
}

FString FEdGraphSchemaAction_DataflowVariable::CategoryFromFullName(FName FullName)
{
	const FString StrFullName(FullName.ToString());
	int32 DotIndex = 0;
	if (StrFullName.FindChar('|', DotIndex))
	{
		return StrFullName.Left(DotIndex);
	}
	return {};
}

FString FEdGraphSchemaAction_DataflowVariable::NameFromFullName(FName FullName)
{
	const FString StrFullName(FullName.ToString());
	int32 DotIndex = 0;
	if (StrFullName.FindChar('|', DotIndex))
	{
		return StrFullName.Right(StrFullName.Len() - DotIndex + 1);
	}
	return StrFullName;
}

UDataflow* FEdGraphSchemaAction_DataflowVariable::GetDataflowAsset() const
{
	if (DataflowInstanceInterface)
	{
		return DataflowInstanceInterface->GetDataflowInstance().GetDataflowAsset();
	}
	return nullptr;
}

bool FEdGraphSchemaAction_DataflowVariable::CanRenameItem(FText NewName) const
{
	if (const UDataflow* DataflowAsset = GetDataflowAsset())
	{
		const FString NewVariableName(NewName.ToString());
		if (NewVariableName.Contains("|"))
		{
			return false;
		}
		const bool bVariableAlreadyExists = (nullptr != DataflowAsset->Variables.FindPropertyDescByName(FName(NewVariableName)));
		return !bVariableAlreadyExists;
	}
	return false;
}

void FEdGraphSchemaAction_DataflowVariable::RenameItem(FText NewName)
{
	if (UDataflow* DataflowAsset = GetDataflowAsset())
	{
		FName NewVariableName;
		if (VariableCategory.IsEmpty())
		{
			NewVariableName = FName(NewName.ToString());
		}
		else
		{
			NewVariableName = FName(FString::Format(TEXT("{0}|{1}"), { VariableCategory, NewName.ToString() }));
		}
		UE::Dataflow::FEditAssetUtils::RenameVariable(DataflowAsset, FullVariableName, NewVariableName);
	}
}

void FEdGraphSchemaAction_DataflowVariable::CopyItemToClipboard()
{
	UE::Dataflow::FEditAssetUtils::CopyVariableToClipboard(GetDataflowAsset(), GetFullVariableName());
}

void FEdGraphSchemaAction_DataflowVariable::PasteItemFromClipboard()
{
	UE::Dataflow::FEditAssetUtils::PasteVariableFromClipboard(GetDataflowAsset());
}

void FEdGraphSchemaAction_DataflowVariable::SetVariableType(const FEdGraphPinType& PinType)
{
	if (UDataflow* DataflowAsset = GetDataflowAsset())
	{
		UE::Dataflow::FEditAssetUtils::SetVariableType(DataflowAsset, FullVariableName, PinType);
	}
}

void FEdGraphSchemaAction_DataflowVariable::DeleteItem()
{
	UE::Dataflow::FEditAssetUtils::DeleteVariable(GetDataflowAsset(), GetFullVariableName());
}

void FEdGraphSchemaAction_DataflowVariable::DuplicateItem()
{
	UE::Dataflow::FEditAssetUtils::DuplicateVariable(GetDataflowAsset(), GetFullVariableName());
}

/** Execute this action, given the graph and schema, and possibly a pin that we were dragged from. Returns a node that was created by this action (if any). */
UEdGraphNode* FEdGraphSchemaAction_DataflowVariable::PerformAction(class UEdGraph* ParentGraph, UEdGraphPin* FromPin, const FVector2D Location, bool bSelectNewNode)
{
	// TODO : move this code to the FEditableDataflow eventually 
	UEdGraphNode* NewEdNode = nullptr;
	if (TSharedPtr<FAssetSchemaAction_Dataflow_CreateNode_DataflowEdNode>  VariableNodeAction = FAssetSchemaAction_Dataflow_CreateNode_DataflowEdNode::CreateAction(ParentGraph, "FGetDataflowVariableNode", FullVariableName))
	{
		UDataflowEdNode* DataflowEdNode = Cast<UDataflowEdNode>(VariableNodeAction->PerformAction(ParentGraph, nullptr, Location, false));
		NewEdNode = DataflowEdNode;

		if (DataflowEdNode)
		{
			if (TSharedPtr<FGetDataflowVariableNode> VariableNode = StaticCastSharedPtr<FGetDataflowVariableNode>(DataflowEdNode->GetDataflowNode()))
			{
				if (UDataflow* DataflowAsset = GetDataflowAsset())
				{
					VariableNode->SetVariable(DataflowAsset, FullVariableName);
					DataflowEdNode->UpdatePinsFromDataflowNode();
					ParentGraph->NotifyNodeChanged(DataflowEdNode);
				}
			}
		}
	}
	return NewEdNode;
}
/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
FGraphSchemaActionDragDropAction_DataflowVariable::FGraphSchemaActionDragDropAction_DataflowVariable()
	: FGraphSchemaActionDragDropAction()
{}

TSharedRef<FGraphSchemaActionDragDropAction_DataflowVariable> FGraphSchemaActionDragDropAction_DataflowVariable::New(TSharedPtr<FEdGraphSchemaAction_DataflowVariable> InAction)
{
	TSharedRef<FGraphSchemaActionDragDropAction_DataflowVariable> Operation = MakeShareable(new FGraphSchemaActionDragDropAction_DataflowVariable);
	Operation->VariableAction = InAction;
	Operation->SourceAction = InAction;
	Operation->Construct();
	return Operation;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FEdGraphSchemaAction_DataflowSubGraph::FEdGraphSchemaAction_DataflowSubGraph()
	: FEdGraphSchemaAction()
{
}

FEdGraphSchemaAction_DataflowSubGraph::FEdGraphSchemaAction_DataflowSubGraph(IDataflowInstanceInterface* InDataflowInstanceInterface, FName InSubgraphName)
	: FEdGraphSchemaAction(
		FText::GetEmpty(),
		LOCTEXT("Description", "Description"),
		LOCTEXT("Tooltip", "Tooltip"),
		/*InGrouping*/0,
		/*Keywords*/FText::GetEmpty(),
		(int32)UE::Dataflow::ESchemaActionSectionID::SUBGRAPHS)
	, SubGraphName(InSubgraphName)
	, DataflowInstanceInterface(InDataflowInstanceInterface)
{
}

UEdGraphNode* FEdGraphSchemaAction_DataflowSubGraph::PerformAction(class UEdGraph* ParentGraph, UEdGraphPin* FromPin, const FVector2D Location, bool bSelectNewNode)
{
	// NOT YET IMPLEMENTED
	// Should drop a node that represents the subgraph
	return nullptr;
}

bool FEdGraphSchemaAction_DataflowSubGraph::CanRenameItem(FText NewName) const
{
	if (const UDataflow* DataflowAsset = GetDataflowAsset())
	{
		const bool bSubGraphAlreadyExists = (nullptr != DataflowAsset->FindSubGraphByName(FName(NewName.ToString())));
		return !bSubGraphAlreadyExists;
	}
	return false;
}

void FEdGraphSchemaAction_DataflowSubGraph::RenameItem(FText NewName)
{
	// NOT YET IMPLEMENTED
}

void FEdGraphSchemaAction_DataflowSubGraph::CopyItemToClipboard()
{
	// NOT YET IMPLEMENTED
}

void FEdGraphSchemaAction_DataflowSubGraph::PasteItemFromClipboard()
{
	// NOT YET IMPLEMENTED
}

void FEdGraphSchemaAction_DataflowSubGraph::DeleteItem()
{
	// NOT YET IMPLEMENTED
}

void FEdGraphSchemaAction_DataflowSubGraph::DuplicateItem()
{
	// NOT YET IMPLEMENTED
}

UDataflow* FEdGraphSchemaAction_DataflowSubGraph::GetDataflowAsset() const
{
	if (DataflowInstanceInterface)
	{
		return DataflowInstanceInterface->GetDataflowInstance().GetDataflowAsset();
	}
	return nullptr;
}


#undef LOCTEXT_NAMESPACE