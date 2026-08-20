// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PhysicsAsyncInput : ModuleRules
{
	public PhysicsAsyncInput(ReadOnlyTargetRules Target) : base(Target)
	{
		// Uncomment this line to make for easier debugging
	    //OptimizeCode = CodeOptimization.Never;

		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Enable truncation warnings in this plugin
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				"Core",
				"CoreUObject",
				"DeveloperSettings",
				"Engine",
				"EnhancedInput",
				"InputCore",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Chaos",
				"PhysicsCore",
			}
		);
	}
}
