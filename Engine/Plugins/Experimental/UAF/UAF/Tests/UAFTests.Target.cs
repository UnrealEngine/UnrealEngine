// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.All)]
public class UAFTestsTarget : TestTargetRules
{
	public UAFTestsTarget(TargetInfo Target) : base(Target)
	{
		bUsePlatformFileStub = true;
		bMockEngineDefaults = true;

		bCompileAgainstEngine = true;
		bCompileAgainstApplicationCore = true;

#if !UE_6_0_OR_LATER
		// UE6 deprecates bTestsRequireEngine (bCompileAgainstEngine is enough there).
		// UE5's LowLevelTestsRunner still checks it before adding its Engine dependency.
		bTestsRequireEngine = true;
#endif
		
		bWarningsAsErrors = true;

	    // Setup like any other target: set compilation flags, global definitions etc.
        GlobalDefinitions.Add("CATCH_CONFIG_ENABLE_BENCHMARKING=1");
        
        GlobalDefinitions.Add("WITH_SERIALIZE_FROM_MISMATCHED_TAG=1");
	}
}
