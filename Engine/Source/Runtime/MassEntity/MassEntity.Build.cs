// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class MassEntity : ModuleRules
{
	public MassEntity(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

		PublicDependencyModuleNames.AddRange([
			"Core",
			"CoreUObject",
			"Engine",
			"DeveloperSettings",
			"MassCore",
			"TraceLog",
		]);

		PrivateDependencyModuleNames.AddRange([
			"RewindDebuggerRuntimeInterface",
		]);

		if (Target.bBuildEditor || Target.bCompileAgainstEditor)
		{
			PrivateDependencyModuleNames.AddRange([
				"EditorSubsystem",
				"UnrealEd",
			]);

			PrivateIncludePathModuleNames.AddRange([
				"UnrealEd",
			]);
		}

		if (Target.bBuildDeveloperTools)
		{
			DynamicallyLoadedModuleNames.Add("MassEntityTestSuite");
		}
	}
}
