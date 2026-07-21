// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TedsQueryStack : ModuleRules
{
	public TedsQueryStack(ReadOnlyTargetRules Target) : base(Target)
	{
		// Enable truncation warnings in this module
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		bForceIncludeTestsFolder = true;

		if (Target.bBuildEditor)
		{
			PublicIncludePaths.AddRange(new string[] {});
			PrivateIncludePaths.AddRange(new string[] {});

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"MassCore",
					"TypedElementFramework",
				});

			DynamicallyLoadedModuleNames.AddRange(new string[] {});
		}
	}
}
