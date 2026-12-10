// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class EnhancedInputTestsTarget : TestTargetRules
{
	public EnhancedInputTestsTarget(TargetInfo Target) : base(Target)
	{
		// Stub file IO during startup so CDO ConstructorHelpers loads (e.g. UCanvas textures) stay
		// inert; the runner restores the real platform file before the tests run so that
		// DataDrivenPlatformInfo and config files can be read.
		bUsePlatformFileStub = true;
		bMockEngineDefaults = true;

		bCompileAgainstEngine = true;
		bCompileAgainstApplicationCore = true;

		// The Enhanced Input tests are UE automation framework tests (IMPLEMENT_SIMPLE_AUTOMATION_TEST)
		// shared with the in-editor automation pass, not Catch2 tests, so automation test support must
		// be compiled back in (TestTargetRules disables it by default).
		bForceDisableAutomationTests = false;
		bForceCompileDevelopmentAutomationTests = true;
	}
}
