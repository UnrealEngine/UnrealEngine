// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

namespace UnrealBuildTool.Rules
{
	public class NavigationTestSuite : ModuleRules
	{
		public NavigationTestSuite(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"AITestSuite",
					"NavigationSystem",
				}
			);

			if (Target.bCompileRecast)
			{
				PrivateDependencyModuleNames.Add("Navmesh");
			}

			if (Target.bCompileAgainstEditor)
			{
				PrivateDependencyModuleNames.Add("UnrealEd");
			}
		}
	}
}
