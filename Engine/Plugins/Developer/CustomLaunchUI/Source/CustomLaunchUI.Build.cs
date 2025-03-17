// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CustomLaunchUI : ModuleRules
{
	public CustomLaunchUI(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
		[
			"Core",
			"CoreUObject",
			"LauncherServices",
			"TargetPlatform",
			"DesktopPlatform",
			"ApplicationCore",
			"InputCore",
			"Slate",
			"SlateCore",
			"WorkspaceMenuStructure",
			"ToolWidgets",
			"TargetDeviceServices",
			"PropertyEditor",
			"Projects",
			"DeveloperToolSettings",
		]);
	}
}
