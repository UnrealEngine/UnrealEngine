// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeAnimClassParameter.h"

#include "MuCOE/EdGraphSchema_CustomizableObject.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeAnimClassParameter)

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


FName UCONodeAnimClassParameter::GetCategory() const
{
	return UEdGraphSchema_CustomizableObject::PC_AnimClass_Passthrough;
}

#undef LOCTEXT_NAMESPACE
