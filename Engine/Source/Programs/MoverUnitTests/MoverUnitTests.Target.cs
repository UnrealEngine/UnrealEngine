// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms("Win64", "Mac", "Linux")]
public class MoverUnitTestsTarget : TestTargetRules
{
	public MoverUnitTestsTarget(TargetInfo Target) : base(Target)
	{
		bCompileAgainstEngine = true;
		bCompileAgainstApplicationCore = true;
		bUsePlatformFileStub = true;
		bMockEngineDefaults = true;

		bUsesSlate = false;

		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
	}
}
