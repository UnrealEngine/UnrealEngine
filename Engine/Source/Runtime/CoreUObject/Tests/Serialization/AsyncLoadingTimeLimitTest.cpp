// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "HAL/IConsoleManager.h"
#include "Serialization/AsyncPackageLoader.h"
#include "TestHarness.h"

// The async loading time limits that StaticTick callers pass in live in CoreUObject, with their console variables. Projects
// set them by those names: Engine applies [/Script/Engine.StreamingSettings] from Engine.ini as console variables, and
// device profiles and the Streaming page of the Project Settings use the same names.
TEST_CASE("CoreUObject::AsyncLoading::TimeLimitConsoleVariables", "[CoreUObject][AsyncLoading]")
{
	IConsoleVariable* TimeLimit = IConsoleManager::Get().FindConsoleVariable(TEXT("s.AsyncLoadingTimeLimit"));
	IConsoleVariable* UseFullTimeLimit = IConsoleManager::Get().FindConsoleVariable(TEXT("s.AsyncLoadingUseFullTimeLimit"));
	REQUIRE(TimeLimit);
	REQUIRE(UseFullTimeLimit);

	const float OldTimeLimit = GAsyncLoadingTimeLimit;
	const int32 OldUseFullTimeLimit = GAsyncLoadingUseFullTimeLimit;
	CHECK(TimeLimit->GetFloat() == OldTimeLimit);
	CHECK(UseFullTimeLimit->GetInt() == OldUseFullTimeLimit);

	// Writes at constructor priority leave the priority as it was; anything set at a higher priority would ignore them.
	if ((TimeLimit->GetFlags() & ECVF_SetByMask) != ECVF_SetByConstructor || (UseFullTimeLimit->GetFlags() & ECVF_SetByMask) != ECVF_SetByConstructor)
	{
		WARN("The async loading time limit console variables are set by config or the command line; write checks skipped.");
		return;
	}

	const float NewTimeLimit = OldTimeLimit + 2.5f;
	const int32 NewUseFullTimeLimit = OldUseFullTimeLimit ? 0 : 1;
	TimeLimit->Set(NewTimeLimit, ECVF_SetByConstructor);
	UseFullTimeLimit->Set(NewUseFullTimeLimit, ECVF_SetByConstructor);
	CHECK(GAsyncLoadingTimeLimit == NewTimeLimit);
	CHECK(GAsyncLoadingUseFullTimeLimit == NewUseFullTimeLimit);

	TimeLimit->Set(OldTimeLimit, ECVF_SetByConstructor);
	UseFullTimeLimit->Set(OldUseFullTimeLimit, ECVF_SetByConstructor);
	CHECK(GAsyncLoadingTimeLimit == OldTimeLimit);
	CHECK(GAsyncLoadingUseFullTimeLimit == OldUseFullTimeLimit);
}

#endif // WITH_LOW_LEVEL_TESTS
