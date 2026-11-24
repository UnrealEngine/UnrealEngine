// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AnimGenOffline : ModuleRules
{
	public AnimGenOffline(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"AnimGenOfflineRuntime",
				"CoreUObject",
				"CineCameraRigs",
				"Json",
				"EditorSubsystem",
				"ToolsetCore"
			}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Engine",
				"ImageWrapper",
				"DeveloperSettings",
				"InputCore",
				"ApplicationCore",
				"Slate",
				"SlateCore",
				"ToolMenus",
				"EditorFramework",
				"LevelEditor",
				"UnrealEd",
				"BlueprintGraph",
				"AssetTools",
				"AssetRegistry",
				"SourceControl",
				"ContentBrowser",
				"Projects",
				"MessageLog",
				"PropertyEditor",
				"AnimGraphRuntime",
				"AnimationCore",
				"Sequencer",
				"SequencerCore",
				"MovieScene",
				"UniversalObjectLocator",
				"MovieSceneTracks",
				"MovieSceneAnimMixer",
				"MovieSceneAnimMixerEditor",
				"MovieSceneTools",
				"ControlRig",
				"ControlRigDeveloper",
				"RigVMDeveloper",
				"ControlRigEditor",
				"LevelSequence",
				"LevelSequenceEditor",
				"CinematicCamera",
				"IKRig",
				"IKRigEditor",
				"RHI",
				"RenderCore",
				"UAF",
				"UAFAnimNode",
				"Settings",
				"ToolWidgets",
				"InteractiveToolsFramework",
				"ModelingComponents",
				"MeshModelingToolsEditorOnlyExp",
				"ModelingToolsEditorMode",
				"DrawDebugLibrary",
				"JsonUtilities",
				"Learning",
				"LearningTraining",
				"AsyncFunctionResult",
				"MovieSceneAnimMixerScripting"
			}
			);
	}
}
