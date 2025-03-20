// Copyright Epic Games, Inc. All Rights Reserved.

#include "Pipeline/Pipeline.h"
#include "Nodes/ImageUtilNodes.h"
#include "Nodes/HyprsenseRealtimeNode.h"
#include "Nodes/HyprsenseRealtimeSmoothingNode.h"
#include "Nodes/NeutralFrameNode.h"
#include "FramePathResolver.h"



// VideoExample6 runs the processing pipeline directly to perform a video to animation workflow.
// It does not involve the use of Live Link.

void VideoExample6FrameComplete(TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData)
{
	// Get animation data
	FFrameAnimationData Animation = InPipelineData->MoveData<FFrameAnimationData>(TEXT("Smoothing.Animation Out"));

	// Dump out jaw control value
	UE_LOG(LogTemp, Warning, TEXT("Processed frame %i - Control value %f"), InPipelineData->GetFrameNumber(), Animation.AnimationData.Contains("CTRL_expressions_jawOpen") ? Animation.AnimationData["CTRL_expressions_jawOpen"] : 0);
}

void VideoExample6ProcessComplete(TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData)
{
	if (InPipelineData->GetExitStatus() == UE::MetaHuman::Pipeline::EPipelineExitStatus::Ok)
	{
		UE_LOG(LogTemp, Warning, TEXT("Processing completed"));
	}
	else if (InPipelineData->GetExitStatus() == UE::MetaHuman::Pipeline::EPipelineExitStatus::Aborted)
	{
		UE_LOG(LogTemp, Warning, TEXT("Processing cancelled"));
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("Processing failed: %s"), *InPipelineData->GetErrorNodeMessage());
	}
}

void VideoExample6Run()
{
	const FString ImagePathFormat = "C:/path/%06d.png"; // Replace with a real path

	// Create processing pipeline

	UE::MetaHuman::Pipeline::FPipeline Pipeline;

	// A node to read images from disk. FramePathResolver is setup to load images from a filename format specifier
	// like "C:/path/%06d.png" starting at frame 1
	TSharedPtr<UE::MetaHuman::Pipeline::FUEImageLoadNode> ImageSource = Pipeline.MakeNode<UE::MetaHuman::Pipeline::FUEImageLoadNode>("Image Source");
	ImageSource->FramePathResolver = MakeUnique<UE::MetaHuman::FFramePathResolver>(ImagePathFormat, UE::MetaHuman::FFrameNumberTransformer(1));

	// A node to indicate when a frame with a neutral facial pose and/or position is present, used by the
	// realtime animation to establish focal length and translation origin point
	TSharedPtr<UE::MetaHuman::Pipeline::FNeutralFrameNode> NeutralFrame = Pipeline.MakeNode<UE::MetaHuman::Pipeline::FNeutralFrameNode>("Neutral Frame");

	// A node to perform video to animation solve
	TSharedPtr<UE::MetaHuman::Pipeline::FHyprsenseRealtimeNode> RealtimeMonoSolver = Pipeline.MakeNode<UE::MetaHuman::Pipeline::FHyprsenseRealtimeNode>("RealtimeMonoSolver");
	if (!RealtimeMonoSolver->LoadModels())
	{
		UE_LOG(LogTemp, Warning, TEXT("Failed to load realtime model"));
	}

	// A node to smooth the realtime animation
	TSharedPtr<UE::MetaHuman::Pipeline::FHyprsenseRealtimeSmoothingNode> Smoothing = Pipeline.MakeNode<UE::MetaHuman::Pipeline::FHyprsenseRealtimeSmoothingNode>("Smoothing");
	Smoothing->Parameters = FMetaHumanRealtimeSmoothing::GetDefaultSmoothingParams();

	// Connect the image source to the neutral frame node, then the neutral frame to the solver node, then solver to the smoothing node
	Pipeline.MakeConnection(ImageSource, NeutralFrame);
	Pipeline.MakeConnection(NeutralFrame, RealtimeMonoSolver);
	Pipeline.MakeConnection(RealtimeMonoSolver, Smoothing);

	// Run the pipeline
	UE::MetaHuman::Pipeline::FFrameComplete OnFrameComplete;
	OnFrameComplete.AddStatic(&VideoExample6FrameComplete);

	UE::MetaHuman::Pipeline::FProcessComplete OnProcessComplete;
	OnProcessComplete.AddStatic(&VideoExample6ProcessComplete);

	UE::MetaHuman::Pipeline::FPipelineRunParameters PipelineRunParameters;
	PipelineRunParameters.SetMode(UE::MetaHuman::Pipeline::EPipelineMode::PushSyncNodes);
	PipelineRunParameters.SetOnFrameComplete(OnFrameComplete);
	PipelineRunParameters.SetOnProcessComplete(OnProcessComplete);
	PipelineRunParameters.SetRestrictStartingToGameThread(false);
//		PipelineRunParameters.SetVerbosity(ELogVerbosity::VeryVerbose); // uncomment for full logging

	// Run function will block because PushSyncNodes mode is being used which is a synchronous run. 
	// Use PushAsyncNodes for an async run.
	Pipeline.Run(PipelineRunParameters);
}
