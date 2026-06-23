// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class FoliageEdit : ModuleRules
{
	public FoliageEdit(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] 
			{
				"Core",
				"CoreUObject",
				"InputCore",
				"Engine",
				"EditorFramework",
				"EditorSubsystem",
				"UnrealEd",
				"DeveloperToolSettings",
				"Slate",
				"SlateCore",
				"RenderCore",
				"LevelEditor",
				"SceneOutliner",
				"Landscape",
                "PropertyEditor",
                "DetailCustomizations",
                "AssetTools",
                "Foliage",
				"DataLayerEditor",
				"EditorWidgets",
				"ToolWidgets",
			}
		);

	}
}
