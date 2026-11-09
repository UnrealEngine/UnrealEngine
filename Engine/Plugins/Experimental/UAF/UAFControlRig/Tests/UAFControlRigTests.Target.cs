// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class UAFControlRigTestsTarget : TestTargetRules
{
	public UAFControlRigTestsTarget(TargetInfo Target) : base(Target)
	{
		bUsePlatformFileStub = true;
		bMockEngineDefaults = true;

		bCompileAgainstEngine = true;
		bCompileAgainstApplicationCore = true;

#if !UE_6_0_OR_LATER
		bTestsRequireEngine = true;
#endif
		
		bWarningsAsErrors = true;

	    // Setup like any other target: set compilation flags, global definitions etc.
        GlobalDefinitions.Add("CATCH_CONFIG_ENABLE_BENCHMARKING=1");
	}
}
