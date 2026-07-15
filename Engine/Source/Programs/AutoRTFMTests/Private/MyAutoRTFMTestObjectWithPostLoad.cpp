// Copyright Epic Games, Inc. All Rights Reserved.

#include "MyAutoRTFMTestObjectWithPostLoad.h"

UMyAutoRTFMTestObjectWithPostLoad::FPostLoadCallback* UMyAutoRTFMTestObjectWithPostLoad::PostLoadCallback = nullptr;

UMyAutoRTFMTestObjectWithPostLoad::UMyAutoRTFMTestObjectWithPostLoad(const FObjectInitializer& ObjectInitializer /* = FObjectInitializer::Get() */) : Value(42)
{
}

void UMyAutoRTFMTestObjectWithPostLoad::PostLoad()
{
	Super::PostLoad();

	if (PostLoadCallback)
	{
		PostLoadCallback(*this);
	}
}
