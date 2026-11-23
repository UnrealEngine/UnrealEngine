// Copyright Epic Games, Inc. All Rights Reserved.

#include "CONodeBoolParameter.h"

#include "MuCOE/EdGraphSchema_CustomizableObject.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeBoolParameter)

FName UCONodeBoolParameter::GetCategory() const
{
	return UEdGraphSchema_CustomizableObject::PC_Bool;
}
