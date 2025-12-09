// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeMaterialConstant.h"
#include "MuCOE/CustomizableObjectGraph.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeMaterialConstant)

class UCustomizableObjectNodeRemapPins;
struct FPropertyChangedEvent;
struct FSlateBrush;

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"

void UCONodeMaterialConstant::AllocateDefaultPins(UCustomizableObjectNodeRemapPins* RemapPins)
{
	CustomCreatePin(EGPD_Output, UEdGraphSchema_CustomizableObject::PC_Material);
}


FText UCONodeMaterialConstant::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return LOCTEXT("Material_Constant", "Material Constant");
}


FLinearColor UCONodeMaterialConstant::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(UEdGraphSchema_CustomizableObject::PC_Material);
}


FText UCONodeMaterialConstant::GetTooltipText() const
{
	return LOCTEXT("Material_Constant_Tooltip", "Define an Unreal Engine Material that does not change at runtime.");
}

#undef LOCTEXT_NAMESPACE
