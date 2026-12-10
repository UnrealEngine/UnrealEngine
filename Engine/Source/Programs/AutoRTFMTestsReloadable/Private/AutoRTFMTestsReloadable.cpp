// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutoRTFMTestsReloadable.h"
#include "Modules/ModuleManager.h"

// Coverage tests look these functions up by name, so they have C linkage and are
// never inlined.

extern "C" FORCENOINLINE void AutoRTFMTestsReloadableFirst(int* Value)
{
	*Value += 1;
}

extern "C" FORCENOINLINE void AutoRTFMTestsReloadableSecond(int* Value)
{
	*Value += 2;
}

static int GStartupCount = 0;

class FAutoRTFMTestsReloadable final : public IAutoRTFMTestsReloadable
{
public:
	void StartupModule() override
	{
		GStartupCount++;
	}

	int StartupCount() const override
	{
		return GStartupCount;
	}

	void CoverageFirst(int* Value) override
	{
		AutoRTFMTestsReloadableFirst(Value);
	}

	void CoverageSecond(int* Value) override
	{
		AutoRTFMTestsReloadableSecond(Value);
	}
};

IMPLEMENT_MODULE(FAutoRTFMTestsReloadable, AutoRTFMTestsReloadable)
