// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MetaHumanAnimatorScripting : ModuleRules
{
	public MetaHumanAnimatorScripting(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"AsyncFunctionResult",
			"CaptureDataCore",
			"CaptureUtilsEditor",
			"EditorSubsystem",
			"MetaHumanIdentity",
			"MetaHumanPerformance",
			"MetaHumanPipelineCore",
			"MetaHumanSpeech2Face",
			"SpeechAnimationSolver",
			"ToolsetCore",
			"ToolsetRegistry",  // FToolsetImage, the tracked-point overlay of PromoteAndTrackFrame
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"AssetRegistry",
			"AssetTools",  // AssetScriptingUtils: the permission lists a project such as UEFN sets
			"IKRig",
			"ImageCore",
			"ImgMedia",
			"MeshTrackerInterface",
			"MetaHumanBodyTrackerInterface",
			"MetaHumanCaptureData",
			"MetaHumanConfig",
			"MetaHumanCore",
			"MetaHumanCoreTech",
			"MetaHumanCoreTechLib",
			"MetaHumanFaceAnimationSolver",
			"MetaHumanFaceContourTracker",
			"MetaHumanFaceFittingSolver",
			"ToolsetRegistryEditor",  // UToolsetLibrary::ValidateAssetPath
			"UnrealEd",
		});
	}
}