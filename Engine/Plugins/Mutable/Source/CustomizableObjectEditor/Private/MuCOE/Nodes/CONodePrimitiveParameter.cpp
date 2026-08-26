// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodePrimitiveParameter.h"

#include "MuCOE/EdGraphSchema_CustomizableObject.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodePrimitiveParameter)


FName UCONodePrimitiveParameter::GetCategory() const
{
	return UEdGraphSchema_CustomizableObject::PC_Primitive;
}
