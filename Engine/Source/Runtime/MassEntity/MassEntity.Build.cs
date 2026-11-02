// Copyright Epic Games, Inc. All Rights Reserved.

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

		// UE59 TRIM: bExcludeEngineTestModules (default false) keeps the automation-test suite (and the AITestSuite it pulls in,
		// 2.5 MB of a Development wasm) out of a game; the trim profiles set it
		if (Target.bBuildDeveloperTools && !Target.bExcludeEngineTestModules)
		{
			DynamicallyLoadedModuleNames.Add("MassEntityTestSuite");
		}
	}
}
