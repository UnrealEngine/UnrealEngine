// Copyright Epic Games, Inc. All Rights Reserved.

#include "TestObject.h"

UTestInterface::UTestInterface(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
}

UObject* UTestObject::GetStrongObjectReference()
{
    return StrongObjectReference;
}

int32 UTestObject::GetBPOverrideableValue_Implementation()
{
    return 17;
}

FName UTestObject::GetNumberedName(FName BaseName, int32 InNumber)
{
    return FName(BaseName, InNumber);
}