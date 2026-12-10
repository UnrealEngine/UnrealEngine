// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AutoRTFMPartialTestObject.h"
#include "UObject/UObjectPartials.h"
#include "AutoRTFMPartialTestPartials.generated.h"

// Only installed after the CDO has been constructed; kept alive through the final GC.
struct FAutoRTFMPartialTestState
{
	int32 Completed = 0;
	int32 BeginDestroys = 0;
	int32 Destructors = 0;
	bool bAbortInConstructor = false;
	bool bRetryInConstructor = false;
	bool bRetried = false;
};

UPARTIAL(UAutoRTFMPartialTestObject)
struct FAutoRTFMTestPartial
{
	GENERATED_BODY()

	FAutoRTFMTestPartial();
	~FAutoRTFMTestPartial();
	void BeginDestroy();

	// Normal resource-owning member, populated during closed construction.
	UPROPERTY()
	FString Data;

	static FAutoRTFMPartialTestState* State;
};
