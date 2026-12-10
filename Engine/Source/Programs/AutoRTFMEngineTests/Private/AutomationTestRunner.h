// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"
#include "AutoRTFMEngineTests.h"

#if WITH_AUTOMATION_WORKER

namespace AutoRTFM
{

class FAutomationTestRunner
{
public:
	FAutomationTestRunner();
	
	// Returns true if the tests ran successfully.
	AUTORTFM_DISABLE bool RunTests(const TCHAR* TestFilter = nullptr);
};

}
#endif
