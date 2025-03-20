// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoExample5Subject.h"

#include "FramePathResolver.h"
#include "Misc/App.h"



FVideoExample5Subject::FVideoExample5Subject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UMetaHumanLocalLiveLinkSubjectSettings* InSettings, const FString& InImagePathFormat) : FMetaHumanLocalLiveLinkSubject(InLiveLinkClient, InSourceGuid, InSubjectName, InSettings)
{
	// Create processing pipeline

	// A node to read images from disk. FramePathResolver is setup to load images from a filename format specifier
	// like "C:/path/%06d.png" starting at frame 1
	ImageSource = Pipeline.MakeNode<UE::MetaHuman::Pipeline::FUEImageLoadNode>("Image Source");
	ImageSource->FramePathResolver = MakeUnique<UE::MetaHuman::FFramePathResolver>(InImagePathFormat, UE::MetaHuman::FFrameNumberTransformer(1));

	// A node to indicate when a frame with a neutral facial pose and/or position is present, used by the
	// realtime animation to establish focal length and translation origin point
	NeutralFrame = Pipeline.MakeNode<UE::MetaHuman::Pipeline::FNeutralFrameNode>("Neutral Frame");

	// A node to perform video to animation solve
	RealtimeMonoSolver = Pipeline.MakeNode<UE::MetaHuman::Pipeline::FHyprsenseRealtimeNode>("RealtimeMonoSolver");
	if (!RealtimeMonoSolver->LoadModels())
	{
		UE_LOG(LogMetaHumanLocalLiveLinkSubject, Warning, TEXT("Failed to load realtime model"));
	}

	// A node to smooth the realtime animation
	Smoothing = Pipeline.MakeNode<UE::MetaHuman::Pipeline::FHyprsenseRealtimeSmoothingNode>("Smoothing");
	Smoothing->Parameters = FMetaHumanRealtimeSmoothing::GetDefaultSmoothingParams();

	// Connect the image source to the neutral frame node, then the neutral frame to the solver node, then solver to the smoothing node
	Pipeline.MakeConnection(ImageSource, NeutralFrame);
	Pipeline.MakeConnection(NeutralFrame, RealtimeMonoSolver);
	Pipeline.MakeConnection(RealtimeMonoSolver, Smoothing);
}

void FVideoExample5Subject::ExtractPipelineData(TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData)
{
	// This function gets called per frame to extract the Animation and SceneTime info from the pipeline data
	// These form the Live Link data.

	Animation = InPipelineData->MoveData<FFrameAnimationData>(Smoothing->Name + TEXT(".Animation Out"));

	SceneTime = FApp::GetCurrentFrameTime().GetValue();
}
