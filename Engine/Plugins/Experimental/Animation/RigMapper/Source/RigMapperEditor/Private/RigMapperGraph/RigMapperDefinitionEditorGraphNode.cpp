// Copyright Epic Games, Inc. All Rights Reserved.


#include "RigMapperDefinitionEditorGraphNode.h"

#include "SRigMapperDefinitionGraphEditorNode.h"
#include "RigMapperDefinition.h"
#include "RigMapperDefinitionEditorGraph.h"
#include "RigMapperUtils.h"
#include "PropertyEditorModule.h"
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
	if (NodeType == ERigMapperFeatureType::Input)
	{
		return FLinearColor(0.466, 0.969, 0.878);
	}
	if (NodeType == ERigMapperFeatureType::Output)
	{
		return FLinearColor(0.466, 0.969, 0.525);
	}
	if (NodeType == ERigMapperFeatureType::NullOutput)
	{
		return FLinearColor(0.65, 0.969, 0.466);
	}
	if (NodeType == ERigMapperFeatureType::Multiply)
	{
		return FLinearColor(0.969, 0.966, 0.466);
	}
	if (NodeType == ERigMapperFeatureType::SDK)
	{
		return FLinearColor(0.969, 0.717, 0.466);
	}
	if (NodeType == ERigMapperFeatureType::WeightedSum)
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

void URigMapperDefinitionEditorGraphNode::SetupNode(URigMapperDefinition* InDefinition, const FString& InNodeName, ERigMapperFeatureType InNodeType)
{
	NodeName = InNodeName;
	Definition = InDefinition;
	NodeType = InNodeType;
	NodeTitle = FText::FromString(NodeName);	
	if (!Definition.IsValid())
	{
		return;
	}

	// Create features not tracked with Definition and assign the Definition as the owner.
	if (NodeType == ERigMapperFeatureType::Output)
	{
		FRigMapperOutputFeature NewFeature = FRigMapperOutputFeature(NodeName);
		NewFeature.Input = Definition->Outputs[NodeName];
		Definition->Features.Outputs.Add(NewFeature);
	}
	else if (NodeType == ERigMapperFeatureType::Input)
	{
		FRigMapperFeature NewFeature = FRigMapperFeature(NodeName);
		Definition->Features.Inputs.Add(NewFeature);
	}
	else if (NodeType == ERigMapperFeatureType::NullOutput)
	{
		FRigMapperNullOutputFeature NewFeature = FRigMapperNullOutputFeature(NodeName);
		Definition->Features.NullOutputs.Add(NewFeature);
	}
}

void URigMapperDefinitionEditorGraphNode::UpdateNodeFields()
{
	if (!Definition.IsValid())
	{
		return;
	}

	FRigMapperFeature* FeaturePtr = GetNodeFeature();
	if (!FeaturePtr)
	{
		return;
	}

	if (NodeType == ERigMapperFeatureType::WeightedSum || NodeType == ERigMapperFeatureType::SDK)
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
			const TArray<FRigMapperWsInput> Inputs = Feature->OrderedInputs;
			const FRigMapperFeatureRange& Range = Feature->Range;
			const FText MinText = LOCTEXT("RangeMinimum", "min");
			const FText MaxText = LOCTEXT("RangeMaximum", "max");

			for (int32 PinIndex = 0; PinIndex < InputPins.Num(); PinIndex++)
			{
				if (Inputs.IsValidIndex(PinIndex))
				{
					InputPins[PinIndex]->PinFriendlyName = FText::Format(INVTEXT("{0}"), Inputs[PinIndex].Weight);
				}
			}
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

void URigMapperDefinitionEditorGraphNode::RelinkFeature(const FString& InNewInput, UEdGraphPin* InputPin)
{
	if (!Definition.IsValid())
	{
		return;
	}
	FRigMapperFeature* FeaturePtr = GetNodeFeature();
	if (!FeaturePtr)
	{
		return;
	}
	if (!InputPin)
	{
		return;
	}
	TArray<FString> InputNames;
	FeaturePtr->GetInputs(InputNames);
	int32 PinIndex = InputPins.Find(InputPin);
	if (PinIndex == INDEX_NONE)
	{
		return;
	}
	if (InputNames.Num() <= PinIndex)
	{
		// New input should be added to definition.
		FeaturePtr->AddNewInputLink(InNewInput);
	}
	else
	{
		FeaturePtr->RelinkFeature(InNewInput, PinIndex);
	}
	if (NodeType == ERigMapperFeatureType::Output)
	{
		// Definition for Outputs has to be updated manually since RigMapperOutputFeature is created separately.
		if (Definition->Outputs.Contains(NodeName))
		{
			Definition->Outputs[NodeName] = InNewInput;
		}
	}
	Definition->BroadcastDefinitionModified();
}

void URigMapperDefinitionEditorGraphNode::AddNewInputLink(const FString& InNewInput)
{
	if (!Definition.IsValid())
	{
		return;
	}

	FRigMapperFeature* FeaturePtr = GetNodeFeature();
	if (!FeaturePtr)
	{
		return;
	}
	FeaturePtr->AddNewInputLink(InNewInput);
	if (NodeType == ERigMapperFeatureType::Output)
	{
		// Definition for Outputs has to be updated manually since RigMapperOutputFeature is created separately.
		if (Definition->Outputs.Contains(NodeName))
		{
			Definition->Outputs[NodeName] = InNewInput;
		}
	}
	UpdateNodeFields();
	Definition->BroadcastDefinitionModified();
}

void URigMapperDefinitionEditorGraphNode::RemoveLinksToFeature(const FString& InFeatureName)
{
	if (!Definition.IsValid())
	{
		return;
	}

	if (InFeatureName.IsEmpty())
	{
		return;
	}

	FRigMapperFeature* FeaturePtr = GetNodeFeature();
	if (!FeaturePtr)
	{
		return;
	}

	FeaturePtr->RenameInput(InFeatureName, TEXT(""));
	if (NodeType == ERigMapperFeatureType::Output)
	{
		// Definition for Outputs has to be updated manually since RigMapperOutputFeature is created separately.
		if (Definition->Outputs.Contains(NodeName))
		{
			Definition->Outputs[NodeName] = TEXT("");
		}
	}
	Definition->BroadcastDefinitionModified();
}

void URigMapperDefinitionEditorGraphNode::PinConnectionListChanged(UEdGraphPin* Pin)
{
	FRigMapperFeature* FeaturePtr = GetNodeFeature();
	if (!FeaturePtr)
	{
		return;
	}

	if (!Pin)
	{
		return;
	}

	if (Pin->Direction == EGPD_Input && Pin->LinkedTo.Num() == 0)
	{
		RelinkFeature(TEXT(""), Pin);
	}
}

FRigMapperFeature* URigMapperDefinitionEditorGraphNode::GetNodeFeature() const
{
	if (Definition.IsValid())
	{
		return Definition->GetFeature(NodeName, NodeType);
	}
	return nullptr;
}

UEdGraphPin* URigMapperDefinitionEditorGraphNode::CreateInputPin()
{
	return InputPins.Add_GetRef(CreatePin(EEdGraphPinDirection::EGPD_Input, NAME_None, NAME_None, NAME_None));
}

UEdGraphPin* URigMapperDefinitionEditorGraphNode::CreateOutputPin()
{
	return OutputPins.Add_GetRef(CreatePin(EEdGraphPinDirection::EGPD_Output, NAME_None, NAME_None, NAME_None));
}

bool URigMapperDefinitionEditorGraphNode::RemoveInputPin(UEdGraphPin* InPinToRemove)
{	
	bool bPinRemoved = RemovePin(InPinToRemove);
	if (bPinRemoved)
	{
		InputPins.Remove(InPinToRemove);
	}
	return bPinRemoved;
}

void URigMapperDefinitionEditorGraphNode::GetRect(FVector2D& TopLeft, FVector2D& BottomRight) const
{
	TopLeft.X = NodePosX;
	TopLeft.Y = NodePosY;
	BottomRight.X = NodePosX + GetDimensions().X + GetMargin().X;
	BottomRight.Y = NodePosY + GetDimensions().Y + GetMargin().Y;
}

void URigMapperDefinitionEditorGraphNode::UpdateNodeFromFeature(const FPropertyChangedEvent& InPropertyChangedEvent, TWeakPtr<FStructOnScope> InStructContainer)
{
	if (!InStructContainer.IsValid())
	{
		return;
	}
	if (!Definition.IsValid())
	{
		return;
	}
	URigMapperDefinitionEditorGraph* RigMapperGraph = Cast<URigMapperDefinitionEditorGraph>(GetGraph());
	if (!RigMapperGraph)
	{
		return;
	}
	FString OldName = NodeName;
	FRigMapperFeature* FeaturePtr = nullptr;
	if ((InPropertyChangedEvent.ChangeType & EPropertyChangeType::ValueSet) && InPropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(FRigMapperFeature, Name) &&
		InPropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(FRigMapperFeature, Name))
	{
		// Name has been modified, find feature using new name.
		if (const FStrProperty* NameProp = CastField<FStrProperty>(InPropertyChangedEvent.Property))
		{
			void* StructMem = InStructContainer.Pin()->GetStructMemory();
			if (const FString* NamePtr = NameProp->ContainerPtrToValuePtr<FString>(StructMem))
			{
				FeaturePtr = Definition->GetFeature(*NamePtr, NodeType);
			}
		}
	}
	else
	{
		FeaturePtr = GetNodeFeature();
	}	
	if (!FeaturePtr)
	{
		return;
	}

	Modify();
	NodeName = FeaturePtr->Name;

	const FName PropertyName = InPropertyChangedEvent.GetPropertyName();
	// TODO: Refactor with specialized node subclasses for each type
	if (NodeType == ERigMapperFeatureType::Multiply || NodeType == ERigMapperFeatureType::WeightedSum || NodeType == ERigMapperFeatureType::SDK || NodeType == ERigMapperFeatureType::Output)
	{
		TMap<FString, int32> PropertyNameStack;
		InPropertyChangedEvent.GetArrayIndicesPerObject(0, PropertyNameStack);

		const FString InputsProperty = NodeType == ERigMapperFeatureType::WeightedSum ?
			GET_MEMBER_NAME_STRING_CHECKED(FRigMapperWsFeature, OrderedInputs) :
			GET_MEMBER_NAME_STRING_CHECKED(FRigMapperMultiplyFeature, Inputs);

		const int32 PinIndex = PropertyNameStack.Contains(InputsProperty) ? PropertyNameStack.FindRef(InputsProperty) : INDEX_NONE;

		const int32 MinReqPins = NodeType == ERigMapperFeatureType::Multiply ? 2 : 1;

		if (InPropertyChangedEvent.ChangeType & EPropertyChangeType::ArrayClear)
		{	
			// REMOVING ALL INPUTS
			// All inputs are removed but node has to have 2 input pin exposed.
			for (int32 Index = InputPins.Num() - 1; Index >= MinReqPins; --Index)
			{				
				RemoveInputPin(InputPins[Index]);
			}
			// Break remaining input links.
			for (UEdGraphPin* InPin : InputPins)
			{
				InPin->BreakAllPinLinks();
			}
			FeaturePtr->ClearInputs();
		}
		else if (InPropertyChangedEvent.ChangeType & EPropertyChangeType::ArrayRemove)
		{
			// REMOVING A SINGLE INPUT
			if (PinIndex != INDEX_NONE && InputPins.IsValidIndex(PinIndex))
			{
				if (InputPins.Num() > MinReqPins)
				{
					RemoveInputPin(InputPins[PinIndex]);
				}
				else
				{
					InputPins[PinIndex]->BreakAllPinLinks();
				}
				FeaturePtr->UpdateFromDetails();
			}
		}
		else if (InPropertyChangedEvent.ChangeType & EPropertyChangeType::ArrayAdd)
		{
			// ADDING A NEW (EMPTY) INPUT
			if (PinIndex != INDEX_NONE) // This will be true only for WS and Multiply features
			{
				TArray<FString> Inputs;
				FeaturePtr->GetInputs(Inputs);
				if (Inputs.Num() > InputPins.Num())
				{
					CreateInputPin();
					FeaturePtr->UpdateFromDetails();
				}
			}
		}
		else if (InPropertyChangedEvent.ChangeType & EPropertyChangeType::ValueSet)
		{
			if ((PinIndex != INDEX_NONE && InPropertyChangedEvent.GetMemberPropertyName() == InputsProperty) ||				// For WS and Multiply features
				InPropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(FRigMapperSdkFeature, Input))		// For SDK and Output features
			{
				// CHANGING AN INPUT NAME
				URigMapperDefinitionEditorGraphNode* LinkedNode = nullptr;
				TArray<FString> Inputs;
				FeaturePtr->GetInputs(Inputs);
				const int32 InputIndex = PinIndex == INDEX_NONE ? 0 : PinIndex;
				if (InputPins.IsValidIndex(InputIndex))
				{
					InputPins[InputIndex]->BreakAllPinLinks();
					if (Inputs.IsValidIndex(InputIndex))
					{
						const FString InputName = Inputs[InputIndex];
						LinkedNode = RigMapperGraph->FindFeatureNodeByName(InputName);
						if (LinkedNode)
						{
							InputPins[InputIndex]->MakeLinkTo(LinkedNode->GetOutputPin());
						}
					}
				}
				FeaturePtr->UpdateFromDetails();
			}
			else if (PinIndex != INDEX_NONE && NodeType == ERigMapperFeatureType::WeightedSum && InPropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(FRigMapperWsInput, Weight))
			{
				// CHANGING WS INPUT WEIGHT
				FeaturePtr->UpdateFromDetails();
			}
		}
	}

	if (NodeName != OldName)
	{
		bool bDuplicateNodeName = false;
		if (NodeType == ERigMapperFeatureType::Output || NodeType == ERigMapperFeatureType::NullOutput)
		{
			bDuplicateNodeName = RigMapperGraph->FindOutputNodeByName(NodeName) != nullptr;						
		}
		else
		{
			bDuplicateNodeName = RigMapperGraph->FindFeatureNodeByName(NodeName) != nullptr;
		}
		NodeName = FRigMapperUtils::GenerateUniqueFeatureName(Definition, NodeName, NodeType);
		// Node name must be unique.
		// TODO: Inform user about the warning.
		FeaturePtr->Name = NodeName;

		if (NodeType != ERigMapperFeatureType::Output && NodeType != ERigMapperFeatureType::NullOutput) // Output and NullOutput nodes don't have output pins.
		{
			// Update inputs of all nodes directly connected to this node.
			for (UEdGraphPin* OutPin : OutputPins) // It will always be one output pin.
			{
				for (UEdGraphPin* LinkedPin : OutPin->LinkedTo)
				{
					if (URigMapperDefinitionEditorGraphNode* LinkedNode = Cast<URigMapperDefinitionEditorGraphNode>(LinkedPin->GetOwningNode()))
					{
						LinkedNode->RelinkFeature(NodeName, LinkedPin);
					}
				}
			}
		}
		// Input, Output and NullOutput need to update their Definition data from Feature.
		if (NodeType == ERigMapperFeatureType::Input)
		{
			int32 OutIndex;
			Definition->Inputs.Find(OldName, OutIndex);
			if (OutIndex != INDEX_NONE)
			{
				Definition->Inputs[OutIndex] = NodeName;
			}
		}
		else if (NodeType == ERigMapperFeatureType::Output)
		{
			if (FString* Input = Definition->Outputs.Find(OldName))
			{
				FString TempInput = MoveTemp(*Input);
				Definition->Outputs.Remove(OldName);
				Definition->Outputs.Add(NodeName, TempInput);
			}			
		}
		else if (NodeType == ERigMapperFeatureType::NullOutput)
		{
			int32 OutIndex;
			Definition->NullOutputs.Find(OldName, OutIndex);
			if (OutIndex != INDEX_NONE)
			{
				Definition->NullOutputs[OutIndex] = NodeName;
			}
		}
		// Update node map.
		RigMapperGraph->UpdateNodeNameInMap(OldName, NodeName, NodeType);
	}
		
	NodeTitle = FText::FromString(NodeName);
	UpdateNodeFields();
	Definition->PostEditChangeProperty(const_cast<FPropertyChangedEvent&>(InPropertyChangedEvent));
}

#undef LOCTEXT_NAMESPACE
