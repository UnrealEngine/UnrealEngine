// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeAnimClassVariation.h"

#include "MuCOE/EdGraphSchema_CustomizableObject.h"


FName UCONodeAnimClassVariation::GetCategory() const
{
	return UEdGraphSchema_CustomizableObject::PC_AnimClass_Passthrough;
}
