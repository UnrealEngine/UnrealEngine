// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeSkeletalMeshSectionBase.h"

#include "MuCOE/EdGraphSchema_CustomizableObject.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CONodeSkeletalMeshSectionBase)

int32 UCONodeSkeletalMeshSectionBase::GetMeshSectionMaxLOD() const
{
	return MaxLOD;
}

FLinearColor UCONodeSkeletalMeshSectionBase::GetNodeTitleColor() const
{
	return UEdGraphSchema_CustomizableObject::GetPinTypeColor(UEdGraphSchema_CustomizableObject::PC_MeshSection);
}
