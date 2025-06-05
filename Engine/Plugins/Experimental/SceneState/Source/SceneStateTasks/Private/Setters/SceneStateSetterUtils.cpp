// Copyright Epic Games, Inc. All Rights Reserved.

#include "Setters/SceneStateSetterUtils.h"

namespace UE::SceneState
{

bool CallValueSetter(uint8* InDestValuePtr, const FProperty* InDestProperty, const uint8* InSourceValuePtr, int32 InArrayIndex)
{
	if (!ensureMsgf(InArrayIndex >= 0 && InArrayIndex < InDestProperty->ArrayDim, TEXT("Index %d outside property array dim bounds %d!"), InArrayIndex, InDestProperty->ArrayDim))
	{
		return false;
	}

	// No setter, can't call via this method
	if (!InDestProperty->HasSetter())
	{
		return false;
	}

	// Reverse logic of ContainerPtrToValuePtr (i.e. ValuePtrToContainerPtr)
	uint8* const DestContainerPtr = InDestValuePtr - (InDestProperty->GetOffset_ForInternal() + InDestProperty->GetElementSize() * InArrayIndex);

	// check that this reverse logic remains 'up-to-date' with the latest ContainerPtrToValuePtr logic
	checkf(InDestProperty->ContainerPtrToValuePtr<uint8>(DestContainerPtr) == InDestValuePtr, TEXT("ValuePtrToContainerPtr logic outdated. Verify against ContainerPtrToValuePtr."));

	InDestProperty->CallSetter(DestContainerPtr, InSourceValuePtr);
	return true;
}

} // UE::SceneState
