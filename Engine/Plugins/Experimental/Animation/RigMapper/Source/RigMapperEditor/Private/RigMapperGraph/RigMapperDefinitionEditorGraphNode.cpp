// Copyright Epic Games, Inc. All Rights Reserved.


#include "RigMapperDefinitionEditorGraphNode.h"

#include "SRigMapperDefinitionGraphEditorNode.h"
#include "RigMapperDefinition.h"
#include "RigMapperDefinitionEditorGraph.h"
#include "EdGraph/EdGraphPin.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigMapperDefinitionEditorGraphNode)

#define LOCTEXT_NAMESPACE "RigMapperDefinitionEditorGraphNode"

TSharedPtr<SGraphNode> URigMapperDefinitionEditorGraphNode::NodeFactory::CreateNode(UEdGraphNode* Node) const
{
	if (URigMapperDefinitionEditorGraphNode* ThisNode = Cast<URigMapperDefinitionEditorGraphNode>(Node))
	{
		if (URigMapperDefinitionEditorGraph* Graph = Cast<URigMapperDefinitionEditorGraph>(Node->GetGraph()))
		{
			Graph->RequestRefreshLayout(false);
		}

		TSharedRef<SGraphNode> GraphNode = SNew(SRigMapperDefinitionGraphEditorNode, ThisNode);
		GraphNode->SlatePrepass();
		ThisNode->SetDimensions(GraphNode->GetDesiredSize());
		return GraphNode;
	}
	return nullptr;
}

FLinearColor URigMapperDefinitionEditorGraphNode::GetNodeBodyTintColor() const
{
	return GetNodeTitleColor();
}

FLinearColor URigMapperDefinitionEditorGraphNode::GetNodeTitleColor() const
{
	if (NodeType == ERigMapperNodeType::Input)
	{
		return FLinearColor(0.466, 0.969, 0.878);
	}
	if (NodeType == ERigMapperNodeType::Output)
	{
		return FLinearColor(0.466, 0.969, 0.525);
	}
	if (NodeType == ERigMapperNodeType::NullOutput)
	{
		return FLinearColor(0.65, 0.969, 0.466);
	}
	if (NodeType == ERigMapperNodeType::Multiply)
	{
		return FLinearColor(0.969, 0.966, 0.466);
	}
	if (NodeType == ERigMapperNodeType::SDK)
	{
		return FLinearColor(0.969, 0.717, 0.466);
	}
	if (NodeType == ERigMapperNodeType::WeightedSum)
	{
		return FLinearColor(0.65, 0.466, 0.969);
	}
	return FLinearColor(0.969, 0.5, 0.466);
}

void URigMapperDefinitionEditorGraphNode::GetNodeContextMenuActions(class UToolMenu* Menu, class UGraphNodeContextMenuContext* Context) const
{

}

void URigMapperDefinitionEditorGraphNode::AllocateDefaultPins()
{

}

void URigMapperDefinitionEditorGraphNode::SetupNode(URigMapperDefinition* InDefinition, const FString& InNodeName, ERigMapperNodeType InNodeType)
{
	NodeName = InNodeName;
	Definition = InDefinition;
	NodeType = InNodeType;
	NodeTitle = FText::FromString(NodeName);

	if (!Definition.IsValid())
	{
		return;
	}
	FeaturePtr = nullptr;
	IsExternalOwner = false;

	if (NodeType == ERigMapperNodeType::Input && Definition.Get()->Inputs.Contains(NodeName))
	{
		FeaturePtr = new FRigMapperFeature(NodeName);		
	}
	else if (NodeType == ERigMapperNodeType::WeightedSum || NodeType == ERigMapperNodeType::SDK || NodeType == ERigMapperNodeType::Multiply)
	{
		IsExternalOwner = true;
		ERigMapperFeatureType FeatureType;
		if (FRigMapperFeature* Feature = Definition.Get()->Features.Find(NodeName, FeatureType))
		{
			FeaturePtr = Feature;
		}
	}
	else if (NodeType == ERigMapperNodeType::Output)
	{
		if (FString* LinkedInputName = Definition.Get()->Outputs.Find(NodeName))
		{
			FRigMapperOutputFeature* OutputFeature = new FRigMapperOutputFeature(NodeName);
			OutputFeature->Input = *LinkedInputName;			
			FeaturePtr = static_cast<FRigMapperFeature*>(OutputFeature);
		}
	}
	else if (NodeType == ERigMapperNodeType::NullOutput && Definition.Get()->NullOutputs.Contains(NodeName))
	{
		FeaturePtr = new FRigMapperNullOutputFeature(NodeName);
	}

	UpdateNodeFields();
}

void URigMapperDefinitionEditorGraphNode::UpdateNodeFields()
{

	if (!Definition.IsValid())
	{
		return;
	}

	if (!FeaturePtr)
	{
		return;
	}

	if (NodeType == ERigMapperNodeType::WeightedSum || NodeType == ERigMapperNodeType::SDK)
	{
		if (FeaturePtr->GetFeatureType() == ERigMapperFeatureType::SDK)
		{
			TArray<FString> InKeys;
			TArray<FString> OutKeys;

			const TArray<FRigMapperSdkKey>& Keys = static_cast<FRigMapperSdkFeature*>(FeaturePtr)->Keys;

			InKeys.Reserve(Keys.Num());
			OutKeys.Reserve(Keys.Num());
			for (const FRigMapperSdkKey& Key : Keys)
			{
				InKeys.Add(FString::Printf(TEXT("%.*f"), 3, Key.In));
				OutKeys.Add(FString::Printf(TEXT("%.*f"), 3, Key.Out));
			}
			const FString In = FString::Join(InKeys, TEXT(", "));
			const FString Out = FString::Join(OutKeys, TEXT(", "));
			NodeSubtitle = FText::FromString(FString::Printf(TEXT("[%s] > [%s]"), *In, *Out));
		}
		if (FeaturePtr->GetFeatureType() == ERigMapperFeatureType::WeightedSum)
		{
			const FRigMapperWsFeature* Feature = static_cast<FRigMapperWsFeature*>(FeaturePtr);
			const TMap<FString, double>& Inputs = Feature->Inputs;
			const FRigMapperFeatureRange& Range = Feature->Range;
			const FText MinText = LOCTEXT("RangeMinimum", "min");
			const FText MaxText = LOCTEXT("RangeMaximum", "max");

			for (UEdGraphPin* InPin : InputPins)
			{
				for (const UEdGraphPin* OutPin : InPin->LinkedTo)
				{
					const FString LinkedNodeName = OutPin->GetOwningNode()->GetNodeTitle(ENodeTitleType::FullTitle).ToString();
					if (Inputs.Contains(LinkedNodeName))
					{
						InPin->PinFriendlyName = FText::Format(INVTEXT("{0}"), Inputs[LinkedNodeName]);
						FString RangeStr;
						if (Range.bHasLowerBound)
						{
							RangeStr.Appendf(TEXT("%s: %.*f"), *MinText.ToString(), 3, Range.LowerBound);
						}
						if (Range.bHasLowerBound && Range.bHasUpperBound)
						{
							RangeStr.Append(TEXT("\n"));
						}
						if (Range.bHasUpperBound)
						{
							RangeStr.Appendf(TEXT("%s: %.*f"), *MaxText.ToString(), 3, Range.UpperBound);
						}
						NodeSubtitle = FText::FromString(RangeStr);
					}
				}
			}

		}
	}
}

void URigMapperDefinitionEditorGraphNode::RelinkFeature(const FString& InOldInput, const FString& InNewInput)
{
	if (!Definition.IsValid() || !FeaturePtr)
	{
		return;
	}

	if (NodeType == ERigMapperNodeType::Output)
	{
		FRigMapperOutputFeature* Feature = static_cast<FRigMapperOutputFeature*>(FeaturePtr);
		if (Feature)
		{
			Feature->Input = InNewInput;
		}
		if (Definition->Outputs.Contains(NodeName))
		{
			Definition->Outputs[NodeName] = InNewInput;
		}
	}
	else if (NodeType == ERigMapperNodeType::Multiply)
	{
		FRigMapperMultiplyFeature* Feature = static_cast<FRigMapperMultiplyFeature*>(FeaturePtr);
		if (Feature)
		{
			for (int32 i = 0; i < Feature->Inputs.Num(); i++)
			{
				if (Feature->Inputs[i] == InOldInput)
				{
					Feature->Inputs[i] = InNewInput;
				}
			}
		}
	}
	else if (NodeType == ERigMapperNodeType::WeightedSum)
	{
		FRigMapperWsFeature* Feature = static_cast<FRigMapperWsFeature*>(FeaturePtr);
		if (Feature)
		{
			if (double* Weight = Feature->Inputs.Find(InOldInput))
			{
				Feature->Inputs.Remove(InOldInput);
				Feature->Inputs.Add(InNewInput, MoveTemp(*Weight));
			}
		}
	}
	else if (NodeType == ERigMapperNodeType::SDK)
	{
		FRigMapperSdkFeature* Feature = static_cast<FRigMapperSdkFeature*>(FeaturePtr);
		if (Feature)
		{
			Feature->Input = InNewInput;
		}
	}	
}

void URigMapperDefinitionEditorGraphNode::AddNewInputLink(const FString& InNewInput)
{
	if (!Definition.IsValid() || !FeaturePtr)
	{
		return;
	}

	if (NodeType == ERigMapperNodeType::Output)
	{
		FRigMapperOutputFeature* Feature = static_cast<FRigMapperOutputFeature*>(FeaturePtr);
		if (Feature)
		{
			Feature->Input = InNewInput;
		}
		if (Definition->Outputs.Contains(NodeName))
		{
			Definition->Outputs[NodeName] = InNewInput;
		}
	}
	else if (NodeType == ERigMapperNodeType::Multiply)
	{
		FRigMapperMultiplyFeature* Feature = static_cast<FRigMapperMultiplyFeature*>(FeaturePtr);
		if (Feature)
		{
			Feature->Inputs.Add(InNewInput);
		}
	}
	else if (NodeType == ERigMapperNodeType::WeightedSum)
	{
		FRigMapperWsFeature* Feature = static_cast<FRigMapperWsFeature*>(FeaturePtr);
		if (Feature)
		{
			if (!Feature->Inputs.Contains(InNewInput))
			{				
				Feature->Inputs.Add(InNewInput, 1.0f);
			}
		}
	}
	else if (NodeType == ERigMapperNodeType::SDK)
	{
		FRigMapperSdkFeature* Feature = static_cast<FRigMapperSdkFeature*>(FeaturePtr);
		if (Feature)
		{
			Feature->Input = InNewInput;
		}
	}
}

void URigMapperDefinitionEditorGraphNode::BeginDestroy()
{
	if (FeaturePtr)
	{
		if (!IsExternalOwner)
		{
			delete(FeaturePtr);
		}
		FeaturePtr = nullptr;
	}
	Super::BeginDestroy();
}

FRigMapperFeature* URigMapperDefinitionEditorGraphNode::GetNodeFeature() const
{
	return FeaturePtr;
}

UEdGraphPin* URigMapperDefinitionEditorGraphNode::CreateInputPin()
{
	return InputPins.Add_GetRef(CreatePin(EEdGraphPinDirection::EGPD_Input, NAME_None, NAME_None, NAME_None));
}

UEdGraphPin* URigMapperDefinitionEditorGraphNode::CreateOutputPin()
{
	return OutputPins.Add_GetRef(CreatePin(EEdGraphPinDirection::EGPD_Output, NAME_None, NAME_None, NAME_None));
}

void URigMapperDefinitionEditorGraphNode::GetRect(FVector2D& TopLeft, FVector2D& BottomRight) const
{
	TopLeft.X = NodePosX;
	TopLeft.Y = NodePosY;
	BottomRight.X = NodePosX + GetDimensions().X + GetMargin().X;
	BottomRight.Y = NodePosY + GetDimensions().Y + GetMargin().Y;
}

void URigMapperDefinitionEditorGraphNode::UpdateNodeFromFeature()
{
	if (FeaturePtr)
	{
		FString NewName = FeaturePtr->Name;
		
		if (NewName != NodeName && NodeType != ERigMapperNodeType::Output && NodeType != ERigMapperNodeType::NullOutput)
		{
			// Update inputs of all nodes directly connected to this node.
			for (UEdGraphPin* OutPin : OutputPins) // It will always be one output pin.
			{
				for (UEdGraphPin* LinkedPin : OutPin->LinkedTo)
				{
					if (URigMapperDefinitionEditorGraphNode* LinkedNode = Cast<URigMapperDefinitionEditorGraphNode>(LinkedPin->GetOwningNode()))
					{
						LinkedNode->RelinkFeature(NodeName, NewName);
					}
				}
			}
		}

		NodeName = NewName;
		NodeTitle = FText::FromString(NodeName);
		UpdateNodeFields();
	}
}

#undef LOCTEXT_NAMESPACE
