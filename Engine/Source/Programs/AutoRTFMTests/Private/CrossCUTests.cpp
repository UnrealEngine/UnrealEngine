// Copyright Epic Games, Inc. All Rights Reserved.

#include "API.h"
#include "Catch2Includes.h"
#include "CoreTypes.h"

#include <AutoRTFM/AutoRTFMTesting.h>

UE_DISABLE_OPTIMIZATION_SHIP

namespace CrossCU
{
int SomeFunction(int X);
} // CrossCU

TEST_CASE("CrossCU.Call")
{
    AutoRTFM::Testing::Commit([&]
	{
		int Value = CrossCU::SomeFunction(0);
		REQUIRE(Value == 42);
	});
}

UE_ENABLE_OPTIMIZATION_SHIP
