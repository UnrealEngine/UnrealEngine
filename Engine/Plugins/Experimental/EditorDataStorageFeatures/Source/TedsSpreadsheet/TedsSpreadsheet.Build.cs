// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class TedsSpreadsheet : ModuleRules
{
	public TedsSpreadsheet(ReadOnlyTargetRules Target) : base(Target)
	{
		// Enable truncation warnings in this module
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

		if (Target.bBuildEditor)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"TedsTableViewer",
					"TedsQueryStack",
					"TypedElementFramework",
					"PropertyEditor",
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"ApplicationCore",
					"Core",
					"CoreUObject",
					"Engine",
					"InputCore",
					"Slate",
					"SlateCore",
					"ToolWidgets",
					"UnrealEd",
				});
		}
	}
}
