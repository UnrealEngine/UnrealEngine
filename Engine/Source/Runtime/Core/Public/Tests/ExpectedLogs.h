// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tests/WarnFilterScope.h"

// Automation tests declare the log lines they expect with FAutomationTestBase::AddExpectedMessage
#if WITH_LOW_LEVEL_TESTS
#include "TestMacros/ExpectedLogs.h" // HEADER_UNIT_IGNORE
#endif
