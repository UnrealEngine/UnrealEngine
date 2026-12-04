// Copyright Epic Games, Inc. All Rights Reserved.

#include "MockBlackboardKeyType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MockBlackboardKeyType)

UMockBlackboardKeyType::UMockBlackboardKeyType(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	ValueSize = sizeof(int32);
}

void UMockBlackboardKeyType::InitializeMemory(UBlackboardComponent& OwnerComp, uint8* MemoryBlock)
{
	InitializedMemory = MemoryBlock;
}

void UMockBlackboardKeyType::FreeMemory(UBlackboardComponent& OwnerComp, uint8* MemoryBlock)
{
	FreedMemory.Add(MemoryBlock);
}

UMockInstancedBlackboardKeyType::UMockInstancedBlackboardKeyType(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bCreateKeyInstance = true;
}
