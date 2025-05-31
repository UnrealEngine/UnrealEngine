// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimNextTest.generated.h"

#define UE_API ANIMNEXTTESTSUITE_API

//// --- Raw type ---
USTRUCT()
struct FAnimNextTestData
{
	GENERATED_BODY()

	float A = 0.f;
	float B = 0.f;
};

namespace UE::AnimNext::Tests
{

struct FUtils final
{
	// Clean up after tests. Clears transaction buffer, collects garbage
	static UE_API void CleanupAfterTests();
};

}

#undef UE_API
