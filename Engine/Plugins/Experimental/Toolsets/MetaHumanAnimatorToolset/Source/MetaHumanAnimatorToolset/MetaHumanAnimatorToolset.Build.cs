// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MetaHumanAnimatorToolset : ModuleRules
{
    public MetaHumanAnimatorToolset(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PrivateDependencyModuleNames.AddRange(new string[]
        {
            "Core",
            "CoreUObject",
            "Engine",
            "UnrealEd",
            "AssetTools",
            "AssetRegistry",
            "ImgMedia",
            "AsyncFunctionResult",
            "ToolsetRegistry",
            "ToolsetRegistryEditor",
            "MetaHumanPerformance",
            "MetaHumanIdentity",
            "MetaHumanToolsetCore",
            "MetaHumanFaceFittingSolver",
            "MetaHumanConfig",
            "MetaHumanCaptureData",
            "CaptureDataCore",
            "MetaHumanBodyTrackerInterface",
            "MeshTrackerInterface",
            "MetaHumanPipelineCore",
            "MetaHumanCoreTech",
            "MetaHumanCoreTechLib",
            "ImageCore",
            "AnimationData",
            "IKRig",
            "MetaHumanSpeech2Face",
            "SpeechAnimationSolver",
            "MetaHumanFaceContourTracker",
            "MetaHumanFaceAnimationSolver"
        });
    }
}
