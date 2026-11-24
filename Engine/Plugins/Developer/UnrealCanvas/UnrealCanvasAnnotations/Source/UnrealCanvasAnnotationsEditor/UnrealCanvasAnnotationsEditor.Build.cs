// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class UnrealCanvasAnnotationsEditor : ModuleRules
{
	public UnrealCanvasAnnotationsEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"ApplicationCore",
			"CoreUObject",
			"DeveloperSettings",
			"DoodleEditor",
			"EditorSubsystem",
			"Engine",
			"Projects",
			"InputCore",
			"Json",
			"JsonUtilities",
			"ModelContextProtocol",
			"ModelContextProtocolEngine",
			"ToolsetCore",
			"ToolsetRegistry",
			"Slate",
			"SlateCore",
			"ToolMenus",
			"LevelEditor",
			"LevelSequence",
			"MovieScene",
			"Sequencer",
			"PropertyEditor",
			"SceneOutliner",
			"ToolWidgets",
			"UnrealEd",
			"UniversalObjectLocator",
			"UniversalObjectLocatorEditor",
			"WorkspaceMenuStructure",
			"EditorFramework",
			"MaterialEditor",
			"UnrealCanvasAnnotations",
			"UnrealCanvasAnnotationsCapture",
			"RenderCore",
			"RHI",
		});
	}
}
