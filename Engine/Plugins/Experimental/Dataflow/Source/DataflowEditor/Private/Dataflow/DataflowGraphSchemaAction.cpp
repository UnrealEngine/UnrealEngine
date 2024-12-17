// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowGraphSchemaAction.h"

#include "Dataflow/DataflowAssetEditUtils.h"
#include "Dataflow/DataflowInstance.h"
#include "Dataflow/DataflowObject.h"
#include "Dataflow/DataflowSNode.h"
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

static FName GetNodeUniqueName(UDataflow* Dataflow, FString NodeBaseName)
{
	FString Left, Right;
	int32 NameIndex = 1;

	// Check if NodeBaseName already ends with "_dd"
	if (NodeBaseName.Split(TEXT("_"), &Left, &Right, ESearchCase::IgnoreCase, ESearchDir::FromEnd))
	{
		if (Right.IsNumeric())
		{
			NameIndex = FCString::Atoi(*Right);

			NodeBaseName = Left;
		}
	}

	FName NodeUniqueName{ NodeBaseName };
	while (Dataflow->GetDataflow()->FindBaseNode(FName(NodeUniqueName)) != nullptr)
	{
		NodeUniqueName = FName(NodeBaseName + FString::Printf(TEXT("_%02d"), NameIndex));
		NameIndex++;
	}

	return NodeUniqueName;
}

static UDataflowEdNode* CreateNode(UDataflow* Dataflow, UEdGraphPin* FromPin, const FVector2D Location, bool bSelectNewNode, const FName NodeUniqueName, const FName NodeTypeName, TSharedPtr<FDataflowNode> DataflowNodeToDuplicate, bool bCopySettings = false)
{
	if (UE::Dataflow::FNodeFactory* Factory = UE::Dataflow::FNodeFactory::GetInstance())
	{
		if (TSharedPtr<FDataflowNode> DataflowNode =
			Factory->NewNodeFromRegisteredType(
				*Dataflow->GetDataflow(),
				{ FGuid::NewGuid(), NodeTypeName, NodeUniqueName, Dataflow }))
		{
			if (UDataflowEdNode* EdNode = NewObject<UDataflowEdNode>(Dataflow, UDataflowEdNode::StaticClass(), NodeUniqueName))
			{
				Dataflow->Modify();
				if (FromPin != nullptr)
				{
					FromPin->Modify();
				}

				Dataflow->AddNode(EdNode, true, bSelectNewNode);

				// Copy properties from DataflowNodeToDuplicate to DataflowNode
				if (bCopySettings)
				{
					SDataflowEdNode::CopyDataflowNodeSettings(DataflowNodeToDuplicate, DataflowNode);
				}

				EdNode->CreateNewGuid();
				EdNode->PostPlacedNewNode();

				EdNode->SetDataflowGraph(Dataflow->GetDataflow());
				EdNode->SetDataflowNodeGuid(DataflowNode->GetGuid());
				EdNode->AllocateDefaultPins();

				EdNode->AutowireNewNode(FromPin);

				EdNode->NodePosX = Location.X;
				EdNode->NodePosY = Location.Y;

				EdNode->SetFlags(RF_Transactional);

				return EdNode;
			}
		}
	}

	return nullptr;
}

//
//  Created the EdGraph node and bind the guids to the Dataflow's node. 
//
UEdGraphNode* FAssetSchemaAction_Dataflow_CreateNode_DataflowEdNode::PerformAction(class UEdGraph* ParentGraph, UEdGraphPin* FromPin, const FVector2D Location, bool bSelectNewNode)
{
	if (UDataflow* Dataflow = Cast<UDataflow>(ParentGraph))
	{
		// by default use the type name and check if it is unique in the context of the graph
		// if not, then generate a unique name 
		const FString NodeBaseName = GetMenuDescription().ToString();
		FName NodeUniqueName{ NodeBaseName };
		int32 NameIndex = 0;
		while (Dataflow->GetDataflow()->FindBaseNode(FName(NodeUniqueName)) != nullptr)
		{
			NodeUniqueName = FName(NodeBaseName + FString::Printf(TEXT("_%d"), NameIndex));
			NameIndex++;
		}

		return CreateNode(Dataflow, FromPin, Location, bSelectNewNode, NodeUniqueName, NodeTypeName, nullptr);
	}

	return nullptr;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<FAssetSchemaAction_Dataflow_DuplicateNode_DataflowEdNode> FAssetSchemaAction_Dataflow_DuplicateNode_DataflowEdNode::CreateAction(UEdGraph* ParentGraph, const FName& InNodeTypeName)
{
	if (UE::Dataflow::FNodeFactory* Factory = UE::Dataflow::FNodeFactory::GetInstance())
	{
		const UE::Dataflow::FFactoryParameters& Param = Factory->GetParameters(InNodeTypeName);
		if (Param.IsValid())
		{
			const FText ToolTip = FText::FromString(Param.ToolTip.IsEmpty() ? FString("Add a Dataflow node.") : Param.ToolTip);
			const FText NodeName = FText::FromString(Param.DisplayName.ToString());
			const FText Category = FText::FromString(Param.Category.ToString().IsEmpty() ? FString("Dataflow") : Param.Category.ToString());
			const FText Tags = FText::FromString(Param.Tags);
			TSharedPtr<FAssetSchemaAction_Dataflow_DuplicateNode_DataflowEdNode> NewNodeAction(
				new FAssetSchemaAction_Dataflow_DuplicateNode_DataflowEdNode(InNodeTypeName, Category, NodeName, ToolTip, Tags));
			return NewNodeAction;
		}
	}
	return TSharedPtr<FAssetSchemaAction_Dataflow_DuplicateNode_DataflowEdNode>(nullptr);
}

//
//   
//
UEdGraphNode* FAssetSchemaAction_Dataflow_DuplicateNode_DataflowEdNode::PerformAction(class UEdGraph* ParentGraph, UEdGraphPin* FromPin, const FVector2D Location, bool bSelectNewNode)
{
	if (UDataflow* Dataflow = Cast<UDataflow>(ParentGraph))
	{
		FString NodeToDuplicateName = DataflowNodeToDuplicate->GetName().ToString();

		// Check if that is unique, if not then make it unique with an index postfix
		FName NodeUniqueName = GetNodeUniqueName(Dataflow, NodeToDuplicateName);

		return CreateNode(Dataflow, FromPin, Location, bSelectNewNode, NodeUniqueName, NodeTypeName, DataflowNodeToDuplicate, /*bCopySettings=*/true);
	}

	return nullptr;
}

/////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<FAssetSchemaAction_Dataflow_PasteNode_DataflowEdNode> FAssetSchemaAction_Dataflow_PasteNode_DataflowEdNode::CreateAction(UEdGraph* ParentGraph, const FName& InNodeTypeName)
{
	if (UE::Dataflow::FNodeFactory* Factory = UE::Dataflow::FNodeFactory::GetInstance())
	{
		const UE::Dataflow::FFactoryParameters& Param = Factory->GetParameters(InNodeTypeName);
		if (Param.IsValid())
		{
			const FText ToolTip = FText::FromString(Param.ToolTip.IsEmpty() ? FString("Add a Dataflow node.") : Param.ToolTip);
			const FText NodeName = FText::FromString(Param.DisplayName.ToString());
			const FText Category = FText::FromString(Param.Category.ToString().IsEmpty() ? FString("Dataflow") : Param.Category.ToString());
			const FText Tags = FText::FromString(Param.Tags);
			TSharedPtr<FAssetSchemaAction_Dataflow_PasteNode_DataflowEdNode> NewNodeAction(
				new FAssetSchemaAction_Dataflow_PasteNode_DataflowEdNode(InNodeTypeName, Category, NodeName, ToolTip, Tags));
			return NewNodeAction;
		}
	}
	return TSharedPtr<FAssetSchemaAction_Dataflow_PasteNode_DataflowEdNode>(nullptr);
}

static UDataflowEdNode* CreateNodeFromPaste(UDataflow* Dataflow, UEdGraphPin* FromPin, const FVector2D Location, bool bSelectNewNode, const FName NodeUniqueName, const FName NodeTypeName, FString NodeProperties)
{
	if (UE::Dataflow::FNodeFactory* Factory = UE::Dataflow::FNodeFactory::GetInstance())
	{
		if (TSharedPtr<FDataflowNode> DataflowNode =
			Factory->NewNodeFromRegisteredType(
				*Dataflow->GetDataflow(),
				{ FGuid::NewGuid(), NodeTypeName, NodeUniqueName, Dataflow }))
		{
			if (UDataflowEdNode* EdNode = NewObject<UDataflowEdNode>(Dataflow, UDataflowEdNode::StaticClass(), NodeUniqueName))
			{
				Dataflow->Modify();

				Dataflow->AddNode(EdNode, true, bSelectNewNode);

				// Copy properties to DataflowNode
				if (!NodeProperties.IsEmpty())
				{
					DataflowNode->TypedScriptStruct()->ImportText(*NodeProperties, DataflowNode.Get(), nullptr, EPropertyPortFlags::PPF_None, nullptr, DataflowNode->TypedScriptStruct()->GetName(), true);
				}
				// Do any post-import fixup.
				FArchive Ar;
				Ar.SetIsLoading(true);
				DataflowNode->PostSerialize(Ar);

				EdNode->CreateNewGuid();
				EdNode->PostPlacedNewNode();

				EdNode->SetDataflowGraph(Dataflow->GetDataflow());
				EdNode->SetDataflowNodeGuid(DataflowNode->GetGuid());
				EdNode->AllocateDefaultPins();

				EdNode->NodePosX = Location.X;
				EdNode->NodePosY = Location.Y;

				EdNode->SetFlags(RF_Transactional);

				return EdNode;
			}
		}
	}

	return nullptr;
}

//
//   
//
UEdGraphNode* FAssetSchemaAction_Dataflow_PasteNode_DataflowEdNode::PerformAction(class UEdGraph* ParentGraph, UEdGraphPin* FromPin, const FVector2D Location, bool bSelectNewNode)
{
	if (UDataflow* Dataflow = Cast<UDataflow>(ParentGraph))
	{
		FString NodeToDuplicateName = NodeName.ToString();

		// Check if that is unique, if not then make it unique with an index postfix
		FName NodeUniqueName = GetNodeUniqueName(Dataflow, NodeToDuplicateName);

		return CreateNodeFromPaste(Dataflow, FromPin, Location, bSelectNewNode, NodeUniqueName, NodeTypeName, NodeProperties);
	}

	return nullptr;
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

bool FEdGraphSchemaAction_DataflowVariable::CanRenameVariable(FText NewName) const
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

void FEdGraphSchemaAction_DataflowVariable::RenameVariable(FText NewName)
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

void FEdGraphSchemaAction_DataflowVariable::CopyVariableToClipboard()
{
	UE::Dataflow::FEditAssetUtils::CopyVariableToClipboard(GetDataflowAsset(), GetFullVariableName());
}

void FEdGraphSchemaAction_DataflowVariable::PasteVariableFromClipboard()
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

void FEdGraphSchemaAction_DataflowVariable::DeleteVariable()
{
	UE::Dataflow::FEditAssetUtils::DeleteVariable(GetDataflowAsset(), GetFullVariableName());
}

void FEdGraphSchemaAction_DataflowVariable::DuplicateVariable()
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

#undef LOCTEXT_NAMESPACE