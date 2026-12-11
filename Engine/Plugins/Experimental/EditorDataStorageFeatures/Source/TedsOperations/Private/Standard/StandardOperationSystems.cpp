// Copyright Epic Games, Inc. All Rights Reserved.

#include "Standard/StandardOperationSystems.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StandardOperationSystems)

const UScriptStruct* UOpenOperationSystem::GetOperationTag() const
{
	return FOpenOperationTag::StaticStruct();
}

const UScriptStruct* UBrowseOperationSystem::GetOperationTag() const
{
	return FBrowseOperationTag::StaticStruct();
}

const UScriptStruct* UFocusOperationSystem::GetOperationTag() const
{
	return FFocusOperationTag::StaticStruct();
}

const UScriptStruct* USelectOperationSystem::GetOperationTag() const
{
	return FSelectOperationTag::StaticStruct();
}
