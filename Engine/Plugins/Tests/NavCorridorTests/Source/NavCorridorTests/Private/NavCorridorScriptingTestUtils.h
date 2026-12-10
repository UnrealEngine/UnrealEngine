// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RunPython and CaptureScriptError copied from NavigationSystemEditorTests' NavigationScriptingTestUtils.h, kept here so that
// test module stays private to its plugin.

#pragma once

#include "Misc/AutomationTest.h"
#include "Templates/Function.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::NavCorridor::TestUtils
{

enum class EPythonTestOutcome : uint8
{
	Unset,
	Passed,
	Failed,		// Script raised, failed to compile or exited; Test already carries the reason as an error
	Skipped,	// Python could not run (plugin not loaded, or Python disabled); Test carries an info line
};

// Runs Script through the Python plugin's `py` exec command. Script asserts with plain `assert`. A Skipped outcome is not
// a failure: the C++ half of each test still runs.
// The plugin is reached through the console so this module does not depend on it.
EPythonTestOutcome RunPython(FAutomationTestBase& Test, const FString& Script);

// Runs Func with a script frame and returns the captured script error, empty when none was raised. A direct native call
// without a frame captures nothing.
FString CaptureScriptError(TFunction<void()>&& Func);

} // namespace UE::NavCorridor::TestUtils

#endif // WITH_AUTOMATION_TESTS && WITH_EDITOR
