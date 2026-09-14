// Copyright Epic Games, Inc. All Rights Reserved.

#include "Rigs/RigHierarchyKeyLibrary.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigHierarchyKeyLibrary)

bool URigHierarchyKeyLibrary::IsHierarchyKeyElement(const FRigHierarchyKey& InKey)
{
	return InKey.IsElement();
}

bool URigHierarchyKeyLibrary::IsHierarchyKeyComponent(const FRigHierarchyKey& InKey)
{
	return InKey.IsComponent();
}

FRigElementKey URigHierarchyKeyLibrary::GetElementKeyFromHierarchyKey(const FRigHierarchyKey& InKey)
{
	return InKey.GetElement();
}

FRigComponentKey URigHierarchyKeyLibrary::GetComponentKeyFromHierarchyKey(const FRigHierarchyKey& InKey)
{
	return InKey.GetComponent();
}

FRigHierarchyKey URigHierarchyKeyLibrary::MakeHierarchyKeyFromElementKey(const FRigElementKey& InElementKey)
{
	return FRigHierarchyKey(InElementKey);
}

FRigHierarchyKey URigHierarchyKeyLibrary::MakeHierarchyKeyFromComponentKey(const FRigComponentKey& InComponentKey)
{
	return FRigHierarchyKey(InComponentKey);
}
