// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveDebugViewTestActor.h"

#include "Components/SceneComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LiveDebugViewTestActor)

int32 ALiveDebugViewTestActor::CountedValueCalls = 0;

ALiveDebugViewTestActor::ALiveDebugViewTestActor()
{
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("TestRoot"));
	PrimaryActorTick.bCanEverTick = false;
}

int32 ALiveDebugViewTestActor::GetCountedValue() const
{
	++CountedValueCalls;
	return 1;
}
