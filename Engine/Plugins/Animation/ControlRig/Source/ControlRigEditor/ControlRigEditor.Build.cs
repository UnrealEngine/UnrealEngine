// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
    public class ControlRigEditor : ModuleRules
    {
        public ControlRigEditor(ReadOnlyTargetRules Target) : base(Target)
        {
            // This module subscribes to FCoreUObjectDelegates::OnObjectPropertyChanged, which can be broadcast inside an AutoRTFM transaction.
            AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;

            PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"MainFrame",
					"AppFramework",
                    "RigVMEditor",
					"CurveEditor",
                    "InteractiveToolsFramework",
                    "TweeningUtilsEditor",
					"ToolsetCore",
					"AsyncFunctionResult",
					"LevelSequence"
				}
			);

            PrivateDependencyModuleNames.AddRange(
                new string[]
                {
					"AssetDefinition",
                    "Core",
                    "CoreUObject",
					"DetailCustomizations",
					"Documentation",
					"Slate",
                    "SlateCore",
                    "InputCore",
					"Engine",
					"EditorFramework",
					"UnrealEd",
					"BlueprintGraph",
                    "ControlRig",
                    "ControlRigDeveloper",
					"EditorStyle",
					"EditorWidgets",
                    "ApplicationCore",
                    "AnimationCore",
                    "PropertyEditor",
                    "AnimGraph",
                    "AnimGraphRuntime",
                    "MovieScene",
                    "MovieSceneTracks",
                    "MovieSceneTools",
                    "SequencerCore",
                    "Sequencer",
					"LevelSequenceEditor",
                    "ClassViewer",
                    "AssetTools",
                    "ContentBrowser",
					"ContentBrowserData",
                    "LevelEditor",
                    "SceneOutliner",
                    "EditorInteractiveToolsFramework",
                    "GraphEditor",
                    "PropertyPath",
                    "Persona",
                    "UMG",
					"TimeManagement",
                    "PropertyPath",
					"WorkspaceMenuStructure",
					"Json",
					"DesktopPlatform",
					"ToolMenus",
                    "RigVM",
                    "RigVMDeveloper",
                    "RigVMEditor",
					"AnimationEditor",
					"MessageLog",
                    "SequencerScripting",
					"SequencerScriptingEditor",
					"PropertyAccessEditor",
					"KismetWidgets",
					"PythonScriptPlugin",
					"AdvancedPreviewScene",
					"ToolWidgets",
                    "AnimationWidgets",
                    "AnimationEditorWidgets",
                    "ActorPickerMode",
                    "Constraints",
                    "AnimationEditMode",
					"SequencerWidgets",
					"DeveloperSettings",
					"Settings",
					"TweeningUtils",
					"Blutility",
					"UMGEditor",
					"TypedElementFramework"
                }
            );

            bool bAddBlueprintEditorDependency = true;
            if (bAddBlueprintEditorDependency)
            {
	            PublicDependencyModuleNames.Add("Kismet");
            }

            AddEngineThirdPartyPrivateStaticDependencies(Target, "FBX");
        }
    }
}
