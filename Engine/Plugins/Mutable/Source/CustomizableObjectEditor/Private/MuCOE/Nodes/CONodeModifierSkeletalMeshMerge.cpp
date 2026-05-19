// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeModifierSkeletalMeshMerge.h"

#include "CustomizableObjectNodeExposePin.h"
#include "CustomizableObjectNodeObject.h"
#include "CustomizableObjectNodeObjectChild.h"
#include "MuCO/CustomizableObjectCustomVersion.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/GraphTraversal.h"
#include "MuCOE/Nodes/CustomizableObjectNodeComponentMesh.h"
#include "MuCOE/Nodes/CustomizableObjectNodeMacroInstance.h"
#include "MuCOE/Nodes/CustomizableObjectNodeStaticString.h"
#include "ScopedTransaction.h"
#include "MuCOE/CustomizableObjectEditorLogger.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeModifierSkeletalMeshMerge)


#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"

void UCONodeModifierMutableSkeletalMeshMerge::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	Super::AllocateDefaultPins(RemapPins);

	ParentSkeletalMeshNamePin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_String, TEXT("Skeletal Mesh Name"), LOCTEXT("SkeletalMeshName", "Skeletal Mesh Name"));
	OutputPin = CustomCreatePin(EGPD_Output, UEdGraphSchema_CustomizableObject::PC_Modifier);
	
	LODPins.Empty(NumLODs);
	for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
	{
		FString LODName = FString::Printf(TEXT("LOD %d"), LODIndex);

		UEdGraphPin* Pin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_MeshSection, FName(*LODName), FText::FromString(LODName));
		Pin->PinType.ContainerType = EPinContainerType::Array;

		LODPins.Add(Pin);
	}
}


void UCONodeModifierMutableSkeletalMeshMerge::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FProperty* PropertyThatChanged = PropertyChangedEvent.Property;
	if (!PropertyThatChanged)
	{
		return;
	}

	if (PropertyThatChanged->GetFName() == GET_MEMBER_NAME_CHECKED(UCONodeModifierMutableSkeletalMeshMerge, NumLODs))
	{
		ReconstructNode();
	}
}


bool UCONodeModifierMutableSkeletalMeshMerge::IsAffectedByLOD() const
{
	return false;
}


bool UCONodeModifierMutableSkeletalMeshMerge::IsSingleOutputNode() const
{
	// todo UE-225446 : By limiting the number of connections this node can have we avoid a check failure. However, this method should be
	// removed in the future and the inherent issue with 1:n output connections should be fixed in its place
	return true;
}


void UCONodeModifierMutableSkeletalMeshMerge::BackwardsCompatibleFixup(int32 CustomizableObjectCustomVersion)
{
	Super::BackwardsCompatibleFixup(CustomizableObjectCustomVersion);

	if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::EnableMutableMacrosNewVersion)
	{
		if (!ParentSkeletalMeshNamePin.Get())
		{
			ParentSkeletalMeshNamePin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_String, TEXT("Component Name"), LOCTEXT("ComponentName", "Component Name"));
		}
	}
	
	else if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::NodeComponentMeshAddToNumLODs)
	{
		constexpr int32 NewNumLODs = 8;
		
		for (int32 LODIndex = NumLODs; LODIndex < NewNumLODs; ++LODIndex)
		{
			FString LODName = FString::Printf(TEXT("LOD %d"), LODIndex);

			UEdGraphPin* Pin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_MeshSection, FName(*LODName), FText::FromString(LODName));
			Pin->PinType.ContainerType = EPinContainerType::Array;

			LODPins.Add(Pin);
		}
		
		NumLODs = NewNumLODs;

		UEdGraphPin* NamePin = ParentSkeletalMeshNamePin.Get();

		const int32 Index = Pins.IndexOfByPredicate([&](const UEdGraphPin* Pin) { return Pin == NamePin; });
		if (Index != INDEX_NONE)
		{
			Pins.RemoveAt(Index);
			Pins.Add(NamePin);
		}
	}
	
	else if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::ComponentAddSkeletalMeshChangedInputsOrder)
	{
		auto RemappingFunction = [&](UCustomizableObjectNode* Node, UCustomizableObjectNodeRemapPins* Remapper) -> void
		{
			ParentSkeletalMeshNamePin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_String, TEXT("Component Name"), LOCTEXT("ComponentName", "Component Name"));
			OutputPin = CustomCreatePin(EGPD_Output, UEdGraphSchema_CustomizableObject::PC_Component);
	
			LODPins.Empty(NumLODs);
			for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
			{
				FString LODName = FString::Printf(TEXT("LOD %d"), LODIndex);
	
				UEdGraphPin* Pin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_MeshSection, FName(*LODName), FText::FromString(LODName));
				Pin->PinType.ContainerType = EPinContainerType::Array;
	
				LODPins.Add(Pin);
			}
		};
		
		FixupReconstructPins(CreateRemapPinsByName(), RemappingFunction);
	}
	
	else if (CustomizableObjectCustomVersion == FCustomizableObjectCustomVersion::ComponentAddNodeModifierOutputPin)
	{
		// Fixup the Component name pin so it gets to be the Skeletal Mesh name instead
		check(ParentSkeletalMeshNamePin.Get());
		{
			UEdGraphPin* ParentComponentPinPointer = ParentSkeletalMeshNamePin.Get();
				
			TArray<UEdGraphPin*> LinkedTo = ParentComponentPinPointer->LinkedTo;
			if (LinkedTo.Num())
			{
				check (LinkedTo.Num() == 1);
				
				// remove old pin
				ParentComponentPinPointer->BreakAllPinLinks(true, false);
			}
			
			RemovePin(ParentComponentPinPointer);
			
			// Crete the new string pin and leave it at the first position so it appears before the LOD pins
			ParentComponentPinPointer = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_String, TEXT("Skeletal Mesh Name"), LOCTEXT("SkeletalMeshName", "Skeletal Mesh Name"));
			Pins.Remove(ParentComponentPinPointer);
			Pins.Insert(ParentComponentPinPointer, 0);
			
			ParentSkeletalMeshNamePin = ParentComponentPinPointer;
			
			if (LinkedTo.Num())
			{
				ParentSkeletalMeshNamePin.Get()->MakeLinkTo(LinkedTo[0]);
			}
		}
		
		// We have changed the output pin from being of the "component" type to being of the "modifer" type. Make the change for the old nodes
		check(OutputPin.Get());
		
		UCustomizableObjectNode* LinkedNode = nullptr;
		{
			// Get the list of connections that the OutputPin (Component type pin) does have
			const TArray<UEdGraphPin*> PinConnections = OutputPin.Get()->LinkedTo;
			if (PinConnections.Num())
			{
				// The output pin can only be connected to one other node, it does not support multiple connections at the same time
				check(PinConnections.Num() == 1);
				
				UEdGraphNode* OwningNode = PinConnections[0]->GetOwningNode();
				LinkedNode = CastChecked<UCustomizableObjectNode>(OwningNode);
			}
		}
		
		// If the Component output pin was connected to something then resolve the change for that node
		if (LinkedNode)
		{
			auto ReplaceOutputPinLambda = [&]() -> void
			{
				UEdGraphPin* OutputPinPointer = OutputPin.Get();
					
				// Remove component type output pin and create a replacement for it
				OutputPinPointer->BreakAllPinLinks(true, false);
				RemovePin(OutputPinPointer);
		
				OutputPin = CustomCreatePin(EGPD_Output, UEdGraphSchema_CustomizableObject::PC_Modifier);
			};
			
			UEdGraph* Graph = GetGraph();
			check(Graph);
			
			// Based on what node the other node is, perform one connection or another
			if (UCustomizableObjectNodeObject* LinkedBaseObjectNode = Cast<UCustomizableObjectNodeObject>(LinkedNode))
			{
				ReplaceOutputPinLambda();
				
				UEdGraphPin* OtherNodeInputPin = LinkedBaseObjectNode->ModifiersPin();
				OutputPin.Get()->MakeLinkTo(OtherNodeInputPin);
				
				Graph->NotifyNodeChanged(LinkedBaseObjectNode);
			}
			else if (UCustomizableObjectNodeObjectChild* LinkedChildObject = Cast<UCustomizableObjectNodeObjectChild>(LinkedNode))
			{
				ReplaceOutputPinLambda();
				
				UEdGraphPin* OtherNodeInputPin = LinkedChildObject->ModifiersPin();
				OutputPin.Get()->MakeLinkTo(OtherNodeInputPin);
				
				Graph->NotifyNodeChanged(LinkedChildObject);
			}
			else
			{
				// Mark the current output pin as orphan to bring attention to it
				OutputPin.Get()->bOrphanedPin = true;
				SetRefreshNodeWarning();
				
				// Report the problem
				const FText Message = FText::Format(LOCTEXT("UCONodeSkeletalMeshAddTo_FailureToUpdateComponentPinMessage", "The node Component pin is connected to a [{0}] node which has no equivalent modifier based alternative. Manual update will be needed."), FText::FromString(LinkedNode->GetName()));
				FCustomizableObjectEditorLogger::CreateLog(Message)
					.Severity(EMessageSeverity::Warning)
					.Context(*this)
					.BaseObject(false)
					.CustomizableObject(GraphTraversal::GetObject(*this))
					.Log();
				
				// Create a new modifier pin (th e
				OutputPin = CustomCreatePin(EGPD_Output, UEdGraphSchema_CustomizableObject::PC_Modifier);
			}
		}
	}
}


bool UCONodeModifierMutableSkeletalMeshMerge::CanRenamePin(const UEdGraphPin& Pin) const
{
	return Pin.PinType.PinCategory == UEdGraphSchema_CustomizableObject::PC_String;
}


FText UCONodeModifierMutableSkeletalMeshMerge::GetPinEditableName(const UEdGraphPin& Pin) const
{
	const UEdGraphPin* ParentCompNamePin = GetParentSkeletalMeshNamePin();
	if (ParentCompNamePin && ParentCompNamePin->PinId == Pin.PinId)
	{
		return FText::FromName(GetParentSkeletalMeshName());
	}
	else
	{
		return Super::GetPinEditableName(Pin);
	}
}


void UCONodeModifierMutableSkeletalMeshMerge::SetPinEditableName(const UEdGraphPin& Pin, const FText& InValue)
{
	const UEdGraphPin* ParentCompNamePin = GetParentSkeletalMeshNamePin();
	if (ParentCompNamePin && ParentCompNamePin->PinId == Pin.PinId)
	{
		FScopedTransaction LocalTransaction(LOCTEXT("UCustomizableObjectNodeComponent_SetParentComponentPinEditableNameTransaction", "Change ParentComponentName PinName"));
		Modify();
		
		SetParentSkeletalMeshName(FName(*InValue.ToString()));
		PinEditableNameChangedDelegate.Broadcast(Pin, InValue);
	}
	else
	{
		Super::SetPinEditableName(Pin, InValue);
	}
}


FText UCONodeModifierMutableSkeletalMeshMerge::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("ModifierMutableSkeletalMeshMerge_NodeTitle", "Skeletal Mesh Merge");
}


FLinearColor UCONodeModifierMutableSkeletalMeshMerge::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(UEdGraphSchema_CustomizableObject::PC_Modifier);
}


void UCONodeModifierMutableSkeletalMeshMerge::PinConnectionListChanged(UEdGraphPin* Pin)
{
	if (Pin == GetParentSkeletalMeshNamePin())
	{
		GetGraph()->NotifyGraphChanged();
	}
}


FName UCONodeModifierMutableSkeletalMeshMerge::GetParentSkeletalMeshName(TArray<const UCustomizableObjectNodeMacroInstance*>* MacroContext) const
{
	if (const UEdGraphPin* ParentNamePin = GetParentSkeletalMeshNamePin())
	{
		if (const UEdGraphPin* LinkedPin = FollowInputPin(*ParentNamePin))
		{
			const UEdGraphPin* StringPin = GraphTraversal::FindIOPinSourceThroughMacroContext(*LinkedPin, MacroContext);

			if (const UCustomizableObjectNodeStaticString* StringNode = StringPin ? Cast<UCustomizableObjectNodeStaticString>(StringPin->GetOwningNode()) : nullptr)
			{
				return FName(StringNode->Value);
			}
		}
	}

	return ParentSkeletalMeshName;
}


void UCONodeModifierMutableSkeletalMeshMerge::SetParentSkeletalMeshName(const FName& InSkeletalMeshName)
{
	ParentSkeletalMeshName = InSkeletalMeshName;
}


UEdGraphPin* UCONodeModifierMutableSkeletalMeshMerge::GetParentSkeletalMeshNamePin() const
{
	return ParentSkeletalMeshNamePin.Get();
}


#undef LOCTEXT_NAMESPACE

