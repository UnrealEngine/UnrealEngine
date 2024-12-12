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
		UE::Dataflow::EditAssetUtils::RenameVariable(DataflowAsset, FullVariableName, NewVariableName);
	}
}

void FEdGraphSchemaAction_DataflowVariable::CopyVariableToClipboard()
{
	UE::Dataflow::EditAssetUtils::CopyVariableToClipboard(GetDataflowAsset(), GetFullVariableName());
}

void FEdGraphSchemaAction_DataflowVariable::PasteVariableFromClipboard()
{
	UE::Dataflow::EditAssetUtils::PasteVariableFromClipboard(GetDataflowAsset());
}

void FEdGraphSchemaAction_DataflowVariable::SetVariableType(const FEdGraphPinType& PinType)
{
	if (UDataflow* DataflowAsset = GetDataflowAsset())
	{
		UE::Dataflow::EditAssetUtils::SetVariableType(DataflowAsset, FullVariableName, PinType);
	}
}

void FEdGraphSchemaAction_DataflowVariable::DeleteVariable()
{
	UE::Dataflow::EditAssetUtils::DeleteVariable(GetDataflowAsset(), GetFullVariableName());
}

void FEdGraphSchemaAction_DataflowVariable::DuplicateVariable()
{
	UE::Dataflow::EditAssetUtils::DuplicateVariable(GetDataflowAsset(), GetFullVariableName());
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