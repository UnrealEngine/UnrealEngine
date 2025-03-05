// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TedsStyling : ModuleRules
{
	public TedsStyling(ReadOnlyTargetRules Target) : base(Target)
	{
		// Enable truncation warnings in this module
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		if (Target.bBuildEditor)
		{
			PublicIncludePaths.AddRange(new string[] { });
			PrivateIncludePaths.AddRange(new string[] { });

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AppFramework",
					"Core",
					"CoreUObject",
					"Engine",
					"InputCore",
					"SlateCore",
					"Slate",
					"TedsTableViewer",
					"TedsQueryStack",
					"ToolWidgets",
					"WorkspaceMenuStructure"
				});

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"TypedElementFramework",
				});
		}
	}
}
