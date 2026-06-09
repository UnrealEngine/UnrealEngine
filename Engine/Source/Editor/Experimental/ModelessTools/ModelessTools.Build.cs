// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModelessTools : ModuleRules
{
	public ModelessTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"TypedElementFramework",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"Slate",
				"SlateCore",
				"InputCore",
				"InteractiveToolsFramework",
				"EditorInteractiveToolsFramework",
				"ViewportPanelStyle",
				"PropertyEditor",
				"ToolWidgets",
			}
		);
	}
}
