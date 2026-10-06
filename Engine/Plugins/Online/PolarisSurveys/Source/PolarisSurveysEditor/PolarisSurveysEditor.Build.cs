// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PolarisSurveysEditor : ModuleRules
{
	public PolarisSurveysEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Analytics",
				"CoreUObject",
				"Engine",
				"Slate",
				"SlateCore",
				"ToolMenus",
				"UnrealEd",
				"EditorSubsystem",
				"PolarisSurveys",
				"Json",
			});
	}
}