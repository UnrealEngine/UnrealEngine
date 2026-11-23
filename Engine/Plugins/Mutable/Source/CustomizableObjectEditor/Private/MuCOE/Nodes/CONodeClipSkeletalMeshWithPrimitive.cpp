// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeClipSkeletalMeshWithPrimitive.h"

#include "MuCOE/EdGraphSchema_CustomizableObject.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeClipSkeletalMeshWithPrimitive)


#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


FText UCONodeClipSkeletalMeshWithPrimitive::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("ClipSkeletalMeshWithPrimitive_NodeTitle", "Skeletal Mesh Clip With Primitive");
}


FLinearColor UCONodeClipSkeletalMeshWithPrimitive::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(UEdGraphSchema_CustomizableObject::PC_SkeletalMesh);
}


FText UCONodeClipSkeletalMeshWithPrimitive::GetTooltipText() const
{
	return LOCTEXT("ClipSkeletalMeshWithPrimitive_Tooltip", "Removes the part of a Skeletal Mesh that is enclosed inside a primitive.");
}


void UCONodeClipSkeletalMeshWithPrimitive::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	BaseSkeletalMeshPin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_SkeletalMesh, TEXT("Base Skeletal Mesh"), LOCTEXT("ClipSkeletalMeshWithPrimitive_BaseMeshName", "Base Skeletal Mesh"));
	ClipPrimitivePin = CustomCreatePin(EGPD_Input, UEdGraphSchema_CustomizableObject::PC_Primitive, TEXT("Clip Primitive"), LOCTEXT("ClipSkeletalMeshWithPrimitive_ClipPrimitiveName", "Clip Primitive"));

	OutputSkeletalMeshPin = CustomCreatePin(EGPD_Output, UEdGraphSchema_CustomizableObject::PC_SkeletalMesh);
}

#undef LOCTEXT_NAMESPACE
