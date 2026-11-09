// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
public sealed class VerseIoStoreGraphTestsTarget : TestTargetRules
{
	public VerseIoStoreGraphTestsTarget(TargetInfo Target) : base(Target)
	{
		bCompileAgainstCoreUObject = true;
		bCompileAgainstApplicationCore = true;
		bAdaptiveUnityDisablesOptimizations = true;

		EnablePlugins.Add("VerseIoStoreGraph");
	}
}
