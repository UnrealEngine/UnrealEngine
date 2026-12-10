// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class NavDrivablePathTestSuite : ModuleRules
{
	public NavDrivablePathTestSuite(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AITestSuite",
				"Core",
				"CoreUObject",
				"Engine",
				"NavDrivablePath",
				"NavigationSystem",
			}
		);

		// The Recast-backed tests build a navmesh in an editor world through NavigationTestSuite's FNavMeshTestEnvironment, and the
		// authored-map tests load their maps through UnrealEd's FAutomationEditorCommonUtils.
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("NavigationTestSuite");
			PrivateDependencyModuleNames.Add("UnrealEd");
		}
	}
}
