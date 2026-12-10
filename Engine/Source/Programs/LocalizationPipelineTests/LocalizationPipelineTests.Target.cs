// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class LocalizationPipelineTestsTarget : TestTargetRules
{
	public LocalizationPipelineTestsTarget(TargetInfo Target) : base(Target)
	{
		// The pipeline reads config enums through the reflection system, and the plugin scan needs the
		// Projects module, so both have to be available here.
		bCompileAgainstCoreUObject = true;
		bCompileWithPluginSupport = true;

		// Not for the tests themselves, which touch no UI: the pipeline links SourceControl, and that
		// reaches Slate for its dialogs, which does not compile without ApplicationCore.
		bCompileAgainstApplicationCore = true;

		// These tests write and read real files, so they must reach the physical platform file rather
		// than the stub TestTargetRules installs by default.
		bUsePlatformFileStub = false;

		// The pipeline resolves cultures through FInternationalization, which without ICU returns null for all of
		// them, so a compile crashes rather than reporting an unknown culture. Desktop only, matching FoundationTests.
		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Desktop))
		{
			bCompileICU = true;
		}
	}
}
