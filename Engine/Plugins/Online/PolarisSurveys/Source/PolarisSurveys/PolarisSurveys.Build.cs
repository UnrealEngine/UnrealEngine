// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PolarisSurveys : ModuleRules
{
	public PolarisSurveys(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"ApplicationCore",
				"InputCore",
				"Slate",
				"SlateCore",
				"HTTP",
				"Json",
				"JsonUtilities",
				"Analytics",
				"Projects",
			});

		// Deliberately NOT listed: game-specific modules, OnlineSubsystem*, UnrealEd, ToolMenus.
		// The core must stay product-agnostic and usable outside the editor.
	}
}