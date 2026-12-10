// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tests/WarnFilterScope.h"

// Automation tests declare the log lines they expect with FAutomationTestBase::AddExpectedMessage
#if WITH_LOW_LEVEL_TESTS
#include "TestMacros/ExpectedLogs.h" // HEADER_UNIT_IGNORE
#endif
