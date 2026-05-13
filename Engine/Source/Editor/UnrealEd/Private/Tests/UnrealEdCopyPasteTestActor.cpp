// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealEdCopyPasteTestActor.h"

AUnrealEdCopyPasteTestActor::AUnrealEdCopyPasteTestActor()
{
	TestComponent = CreateDefaultSubobject<USceneComponent>(TEXT("TestComponent"));
	RootComponent = TestComponent;
}
