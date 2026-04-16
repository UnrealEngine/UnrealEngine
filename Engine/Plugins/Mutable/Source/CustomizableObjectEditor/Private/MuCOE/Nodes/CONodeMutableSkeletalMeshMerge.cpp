// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeMutableSkeletalMeshMerge.h"

#include "MuCOE/EdGraphSchema_CustomizableObject.h"

class UCustomizableObjectNodeRemapPins;

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


FText UCONodeMutableSkeletalMeshMerge::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("CONodeSkeletalMeshMerge_NodeTitle", "Mutable Skeletal Mesh Merge");
}


FLinearColor UCONodeMutableSkeletalMeshMerge::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(UEdGraphSchema_CustomizableObject::PC_SkeletalMesh);
}


void UCONodeMutableSkeletalMeshMerge::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	// Inputs
	
	const FText BaseSkeletalMeshPinName = LOCTEXT("CONodeSkeletalMeshMerge_BaseSkeletalMeshName", "Base Skeletal Mesh");
	BaseSkeletalMeshPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_SkeletalMesh,  *BaseSkeletalMeshPinName.ToString(), BaseSkeletalMeshPinName);
	
	const FText ToAddSkeletalMeshPinName = LOCTEXT("CONodeSkeletalMeshMerge_ToAddSkeletalMeshName", "To Add Skeletal Mesh");
	ToAddSkeletalMeshPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_SkeletalMesh, *ToAddSkeletalMeshPinName.ToString(), ToAddSkeletalMeshPinName);

	// Output
	
	SkeletalMeshOutputPin = CustomCreatePin(EGPD_Output, UEdGraphSchema_CustomizableObject::PC_SkeletalMesh);
}


#undef LOCTEXT_NAMESPACE