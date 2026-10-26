// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms("Win64", "Linux")]
public class NetTrafficControlTestsTarget : TestTargetRules
{
	public NetTrafficControlTestsTarget(TargetInfo Target) : base(Target)
	{
		bTestsRequireEngine = true;
		bTestsRequireApplicationCore = true;
		bTestsRequireCoreUObject = true;
		bUsePlatformFileStub = true;
		bMockEngineDefaults = true;

		bUsesSlate = false;

		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		GlobalDefinitions.Add("EXPLICIT_TESTS_TARGET=1");
	}
}
