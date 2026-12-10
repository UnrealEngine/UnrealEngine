// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class MovieSceneTools : ModuleRules
{
	public MovieSceneTools(ReadOnlyTargetRules Target) : base(Target)
	{
		AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

		PrivateIncludePaths.AddRange(
            new string[] {
				System.IO.Path.Combine(GetModuleDirectory("UnrealEd"), "Private"), //compatibility for FBX importer
			}
        );

		OverridePackageType = PackageOverrideType.EngineDeveloper;

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"Engine",
                "InputCore",
				"LevelSequence",
				"MovieSceneCapture",
				"UnrealEd",
				"Sequencer",
                "EditorWidgets",
				"SequencerCore",
				"SequencerWidgets",
				"Constraints"
            }
        );

		PrivateDependencyModuleNames.AddRange(
			new string[] {
                "ActorPickerMode",
				"AnimationBlueprintLibrary",
				"AppFramework",
				"CinematicCamera",
				"ClassViewer",
				"DataLayerEditor",
                "CurveEditor",
                "DesktopPlatform",
                "Json",
                "EditorFramework",
				"EditorSubsystem",
				"JsonUtilities",
                "LiveLinkInterface",
                "MessageLog",
				"MovieScene",
				"MovieSceneTracks",
				"BlueprintGraph",
				"Kismet",
                "GraphEditor",
                "ContentBrowser",
				"Slate",
				"SlateCore",
				"SceneOutliner",
                "EditorStyle",
				"PropertyEditor",
				"RenderCore",
				"RHI",
				"SequenceRecorder",
				"SequencerCore",
				"TimeManagement",
				"ToolWidgets",
                "AnimationCore",
				"TimeManagement",
                "XmlParser",
				"ToolMenus",
				"AnimGraphRuntime"
			}
		);

		PrivateIncludePathModuleNames.AddRange(
			new string[] {
                "AssetRegistry",
				"AssetTools",
                "Settings",
                "MainFrame",
                "Analytics",
                "LevelEditor",
				"MaterialEditor", // IMaterialEditorModule vtable, name-loaded
                "VREditor",
            }
        );

		DynamicallyLoadedModuleNames.AddRange(
			new string[] {
                "AssetRegistry",
				"AssetTools",
			    "MainFrame",
				"MaterialEditor",
			}
		);


        AddEngineThirdPartyPrivateStaticDependencies(Target, "FBX");
    }
}
