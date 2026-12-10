// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class FoliageEdit : ModuleRules
{
	public FoliageEdit(ReadOnlyTargetRules Target) : base(Target)
	{
		// Actor deletion notifications perform logical foliage edits in closed code.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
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
