// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
