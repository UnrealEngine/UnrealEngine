// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class ApplicationCoreInputTestsTarget : TestTargetRules
{
	public ApplicationCoreInputTestsTarget(TargetInfo Target) : base(Target)
	{
		bCompileAgainstApplicationCore = true;
		bCompileAgainstCoreUObject = true;

		// The suite is UE automation framework tests (IMPLEMENT_SIMPLE_AUTOMATION_TEST) that live in
		// ApplicationCore and are shared with the in-editor automation pass, not Catch2 tests, so
		// automation test support must be compiled back in (TestTargetRules disables it by default).
		bForceDisableAutomationTests = false;
		bForceCompileDevelopmentAutomationTests = true;
	}
}
