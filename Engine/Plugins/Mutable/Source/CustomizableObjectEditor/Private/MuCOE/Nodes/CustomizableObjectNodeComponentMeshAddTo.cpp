// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CustomizableObjectNodeComponentMeshAddTo.h"

#include "MuCO/CustomizableObjectCustomVersion.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "MuCOE/Nodes/CustomizableObjectNodeComponentMesh.h"


#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"

void UCustomizableObjectNodeComponentMeshAddTo::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	Super::AllocateDefaultPins(RemapPins);

	LODPins.Empty(NumLODs);
	for (int32 LODIndex = 0; LODIndex < NumLODs; ++LODIndex)
	{
		FString LODName = FString::Printf(TEXT("LOD %d"), LODIndex);

		UEdGraphPin* Pin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_Material, FName(*LODName), true);
		LODPins.Add(Pin);
	}

	if (IsInMacro())
	{
		ParentComponentNamePinRef = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_String, FName("Component Name"));
	}

	OutputPin = CustomCreatePin(EGPD_Output, UEdGraphSchema_CustomizableObject::PC_Component, FName(TEXT("Component")));
}


void UCustomizableObjectNodeComponentMeshAddTo::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FProperty* PropertyThatChanged = PropertyChangedEvent.Property;
	if (!PropertyThatChanged)
	{
		return;
	}

	if (PropertyThatChanged->GetFName() == GET_MEMBER_NAME_CHECKED(UCustomizableObjectNodeComponentMeshAddTo, NumLODs))
	{
		ReconstructNode();
	}
}


bool UCustomizableObjectNodeComponentMeshAddTo::IsAffectedByLOD() const
{
	return false;
}


bool UCustomizableObjectNodeComponentMeshAddTo::IsSingleOutputNode() const
{
	// todo UE-225446 : By limiting the number of connections this node can have we avoid a check failure. However, this method should be
	// removed in the future and the inherent issue with 1:n output connections should be fixed in its place
	return true;
}


FText UCustomizableObjectNodeComponentMeshAddTo::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	FText NodeTitle;
	FFormatNamedArguments Args;
	Args.Add(TEXT("ComponentName"), FText::FromName(ParentComponentName));

	if (TitleType == ENodeTitleType::ListView)
	{
		NodeTitle = LOCTEXT("ComponentMeshAdd", "Add To Mesh Component");
	}
	else if (TitleType == ENodeTitleType::EditableTitle)
	{
		NodeTitle = LOCTEXT("ComponentMeshAdd_Edit", "{ComponentName}");
	}
	else
	{
		NodeTitle = LOCTEXT("ComponentMeshAdd_Title", "{ComponentName}\nAdd To Mesh Component");
	}

	return FText::Format(NodeTitle, Args);
}


void UCustomizableObjectNodeComponentMeshAddTo::OnRenameNode(const FString& NewName)
{
	if (!NewName.IsEmpty())
	{
		ParentComponentName = FName(*NewName);
	}
}


FLinearColor UCustomizableObjectNodeComponentMeshAddTo::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(UEdGraphSchema_CustomizableObject::PC_Component);
}


int32 UCustomizableObjectNodeComponentMeshAddTo::GetNumLODs()
{
	return NumLODs;
}


ECustomizableObjectAutomaticLODStrategy UCustomizableObjectNodeComponentMeshAddTo::GetAutoLODStrategy()
{
	return AutoLODStrategy;
}


const TArray<FEdGraphPinReference>& UCustomizableObjectNodeComponentMeshAddTo::GetLODPins() const
{
	return LODPins;
}


UEdGraphPin* UCustomizableObjectNodeComponentMeshAddTo::GetOutputPin() const
{
	return OutputPin.Get();
}


void UCustomizableObjectNodeComponentMeshAddTo::SetOutputPin(const UEdGraphPin* Pin)
{
	OutputPin = Pin;
}


const UCustomizableObjectNode* UCustomizableObjectNodeComponentMeshAddTo::GetOwningNode() const
{
	return this;
}


#undef LOCTEXT_NAMESPACE

