// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.All)]
 public class ChaosRigidPhysicsAsyncTestsTarget : TestTargetRules
 {
     public ChaosRigidPhysicsAsyncTestsTarget(TargetInfo Target) : base(Target)
     {
		bTestsRequireEngine = true;
		bTestsRequireCoreUObject = true;

		bCompileAgainstEngine = true;
		bCompileAgainstCoreUObject = true;
		bMockEngineDefaults = true;
		bUsePlatformFileStub = true;

		bWithLowLevelTestsOverride = true;

		// Enable the new API
		GlobalDefinitions.Add("UE_RIGIDPHYSICS_API_ENABLED=1");

		// Enable constraint handle debugging in Chaos
		GlobalDefinitions.Add("CHAOS_CONSTRAINTHANDLE_DEBUG_ENABLED=1");

		GlobalDefinitions.Add("CATCH_CONFIG_ENABLE_BENCHMARKING=1");

		bWarningsAsErrors = true;
     }
 }