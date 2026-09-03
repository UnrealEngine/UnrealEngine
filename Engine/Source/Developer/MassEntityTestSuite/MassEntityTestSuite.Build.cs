// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

namespace UnrealBuildTool.Rules
{
	public class MassEntityTestSuite : ModuleRules
	{
		public MassEntityTestSuite(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"AITestSuite",
					"MassCore",
					"MassEntity",
				}
			);

			PrivateDependencyModuleNames.Add("DeveloperSettings");

			if (Target.bBuildEditor || Target.bCompileAgainstEditor)
			{
				PrivateIncludePathModuleNames.AddRange([
					"UnrealEd",
				]);
			}

			// Sacrificial module used by module-unloading tests. Declared as dynamically loaded so it gets
			// built alongside the test suite while never being linked against nor loaded by default; tests
			// load it on demand via FModuleManager.
			DynamicallyLoadedModuleNames.Add("MassUnloadingTestModule");
		}
	}
}