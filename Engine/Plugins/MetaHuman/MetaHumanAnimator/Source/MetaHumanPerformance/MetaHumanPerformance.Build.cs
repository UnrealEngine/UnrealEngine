// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MetaHumanPerformance : ModuleRules
{
	public MetaHumanPerformance(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"IKRig",
			"Engine",
			"MetaHumanCaptureData",
			"MetaHumanPipelineCore",
			"MetaHumanPipeline",
			"MetaHumanCoreTech",
			"MetaHumanCoreTechLib",
			"MetaHumanBodyTrackerInterface",
		});

		if (Target.bBuildEditor == true)
		{
			PublicDependencyModuleNames.AddRange(new string[]
			{
				"MetaHumanCoreEditor",
				"CaptureDataEditor"
			});
			PrivateDependencyModuleNames.AddRange(new string[]
			{
				"UnrealEd",
				"ToolWidgets",
			});
		}

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Slate",
			"SlateCore",
			"InputCore",
			"EditorFramework",
			"EditorViewport",
			"MovieSceneTools",
			"MediaCompositing",
			"MediaCompositingEditor",
			"CinematicCamera",
			"MediaAssets",
			"AnimationCore",
			"Sequencer",
			"LevelSequence",
			"LevelSequenceEditor",
			"MovieScene",
			"MovieSceneTracks",
			"ImgMedia",
			"ToolMenus",
			"ControlRig",
			"ControlRigDeveloper",
			"ControlRigEditor",
			"RigLogicModule",
			"RigVM",
			"RigVMDeveloper",
			"Projects",
			"PropertyEditor",
			"NNE",
			"InteractiveToolsFramework",
			"EditorInteractiveToolsFramework",
			"AdvancedPreviewScene",
			"AssetDefinition",
			"CameraCalibrationCore",
			"LensComponent",
			"ContentBrowserData",
			"PerformanceCaptureCore",
			"MetaHumanCore",
			"MetaHumanCoreEditor",
			"MetaHumanImageViewer",
			"MetaHumanImageViewerEditor",
			"MetaHumanIdentity",
			"MetaHumanIdentityEditor",
			"MetaHumanSequencer",
			"MetaHumanToolkit",
			"MetaHumanFaceContourTracker",
			"MetaHumanFaceAnimationSolver",
			"MetaHumanCaptureDataEditor",
			"MetaHumanPlatform",
			"MetaHumanSDKRuntime",
			"CaptureDataCore",
			"MetaHumanCaptureUtils",
			"CaptureDataUtils",
			"AudioPlatformConfiguration",
			"MetaHumanSpeech2Face",
			"SpeechAnimationSolver",
			"MetaHumanBodyTrackerInterface",
			"EditorScriptingUtilities",
			"OutputLog",
			"RHI"
		});
	}
}