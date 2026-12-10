// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.All)]
 public class ChaosDeformableTestsTarget : TestTargetRules
 {
     public ChaosDeformableTestsTarget(TargetInfo Target) : base(Target)
     {
		bCompileAgainstEngine = true;
		bCompileAgainstCoreUObject = true;
		bMockEngineDefaults = true;
		bUsePlatformFileStub = true;

		bCompileAgainstApplicationCore = true;

		bWithLowLevelTestsOverride = true;

		GlobalDefinitions.Add("CATCH_CONFIG_ENABLE_BENCHMARKING=1");
        
		bWarningsAsErrors = true;
     }
 }