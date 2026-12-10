// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class Sequencer : ModuleRules
{
	public Sequencer(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[] {
				"SequencerWidgets",
				"TimeManagement",
				}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ActorPickerMode",
				"AppFramework", 
				"ApplicationCore",
				"AssetRegistry",
				"CinematicCamera",
				"Constraints",
				"ContentBrowser",
				"Core", 
				"CoreUObject", 
				"CurveEditor",
				"DeveloperSettings",
				"InputCore",
				"Engine", 
				"EditorInteractiveToolsFramework",
				"Slate", 
				"SlateCore",
				"SceneOutliner",
				"SequencerCore",
				"EditorStyle",
				"EditorFramework",
				"UnrealEd",
				"DeveloperToolSettings",
				"MovieScene",
				"MovieSceneTracks",
				"MovieSceneCapture",
				"EditorWidgets",
				"BlueprintGraph",
				"LevelSequence",
				"GraphEditor",
				"PropertyEditor",
				"ViewportInteraction",
				"SerializedRecorderInterface",
				"SubobjectDataInterface",
				"ToolMenus",
				"ToolWidgets",
				"TypedElementFramework",
				"TypedElementRuntime",
				"UniversalObjectLocator",
				"RenderCore",
				"WorkspaceMenuStructure"
			}
			);

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("WorkspaceMenuStructure");
		}

		PrivateIncludePathModuleNames.AddRange([
			"DesktopPlatform",
			"LevelEditor",
			"MainFrame", // IMainFrameModule
			"MovieSceneCaptureDialog", // IMovieSceneCaptureDialogModule, name-loaded
			"MovieSceneTools", // ISequencerToolsProvider implementor, name-loaded; header-only uses
		]);

		PublicIncludePathModuleNames.AddRange(
			new string[] {
				"PropertyEditor",
				"SceneOutliner",
				"CurveEditor",
				"Analytics",
				"SequencerCore"
				}
			);

		DynamicallyLoadedModuleNames.AddRange(
			new string[] {
				"LevelEditor",
				"MainFrame",
				"MovieSceneTools",
				}
			);

		// This module needs AutoRTFM so disable the auto-disable since its in an editor-only plugin.
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
	}
}
