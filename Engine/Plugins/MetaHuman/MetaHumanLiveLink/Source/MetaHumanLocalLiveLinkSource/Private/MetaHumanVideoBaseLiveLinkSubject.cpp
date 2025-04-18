// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanVideoBaseLiveLinkSubject.h"

#include "MetaHumanPipelineVideoSourceNode.h"
#include "Nodes/ImageUtilNodes.h"
#include "Nodes/HyprsenseRealtimeNode.h"
#include "Nodes/NeutralFrameNode.h"

#include "Misc/App.h"

DEFINE_LOG_CATEGORY_STATIC(LogMetaHumanVideoBaseLiveLinkSourceProcessing, Log, All);



FMetaHumanVideoBaseLiveLinkSubject::FMetaHumanVideoBaseLiveLinkSubject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UMetaHumanVideoBaseLiveLinkSubjectSettings* InSettings) : FMetaHumanMediaSamplerLiveLinkSubject(InLiveLinkClient, InSourceGuid, InSubjectName, InSettings)
{
	VideoBaseLiveLinkSubjectSettings = InSettings;

	// Create pipeline

	VideoSource = MakeShared<UE::MetaHuman::Pipeline::FVideoSourceNode>("MediaPlayer");

	Rotation = MakeShared<UE::MetaHuman::Pipeline::FUEImageRotateNode>("Rotate");

	NeutralFrame = MakeShared<UE::MetaHuman::Pipeline::FNeutralFrameNode>("NeutralFrame");

	RealtimeMonoSolver = MakeShared<UE::MetaHuman::Pipeline::FHyprsenseRealtimeNode>("RealtimeMonoSolver");
	if (!RealtimeMonoSolver->LoadModels())
	{
		UE_LOG(LogMetaHumanVideoBaseLiveLinkSourceProcessing, Warning, TEXT("Failed to load realtime model"));
	}

	Pipeline.AddNode(VideoSource);
	Pipeline.AddNode(Rotation);
	Pipeline.AddNode(NeutralFrame);
	Pipeline.AddNode(RealtimeMonoSolver);

	Pipeline.MakeConnection(VideoSource, Rotation);
	Pipeline.MakeConnection(Rotation, NeutralFrame);
	Pipeline.MakeConnection(NeutralFrame, RealtimeMonoSolver);

	SetHeadOrientation(InSettings->bHeadOrientation);
	SetHeadTranslation(InSettings->bHeadTranslation);
	SetHeadStabilization(InSettings->bHeadStabilization);
	SetMonitorImage(InSettings->MonitorImage);
	SetRotation(InSettings->Rotation);
	SetFocalLength(InSettings->FocalLength);
}

void FMetaHumanVideoBaseLiveLinkSubject::SetHeadOrientation(bool bInHeadPose)
{
	bHeadOrientation = bInHeadPose;
}

void FMetaHumanVideoBaseLiveLinkSubject::SetHeadTranslation(bool bInHeadTranslation)
{
	bHeadTranslation = bInHeadTranslation;
}

void FMetaHumanVideoBaseLiveLinkSubject::SetHeadStabilization(bool bInHeadStabilization)
{
	RealtimeMonoSolver->SetHeadStabilization(bInHeadStabilization);
}

void FMetaHumanVideoBaseLiveLinkSubject::SetMonitorImage(EHyprsenseRealtimeNodeDebugImage InMonitorImage)
{
	RealtimeMonoSolver->SetDebugImage(InMonitorImage);
}

void FMetaHumanVideoBaseLiveLinkSubject::SetRotation(EMetaHumanVideoRotation InRotation)
{
	float Angle = 0;

	switch (InRotation)
	{
		case EMetaHumanVideoRotation::Zero:
			Angle = 0;
			break;

		case EMetaHumanVideoRotation::Ninety:
			Angle = 90;
			break;

		case EMetaHumanVideoRotation::OneEighty:
			Angle = 180;
			break;

		case EMetaHumanVideoRotation::TwoSeventy:
			Angle = 270;
			break;

		default:
			UE_LOG(LogMetaHumanVideoBaseLiveLinkSourceProcessing, Warning, TEXT("Unsupported rotation"));
			break;
	};

	Rotation->SetAngle(Angle);
}

void FMetaHumanVideoBaseLiveLinkSubject::SetFocalLength(float InFocalLength)
{
	RealtimeMonoSolver->SetFocalLength(InFocalLength);
}

void FMetaHumanVideoBaseLiveLinkSubject::MarkNeutralFrame()
{
	NeutralFrame->bIsNeutralFrame = true;
}

void FMetaHumanVideoBaseLiveLinkSubject::ExtractPipelineData(TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData)
{
	Animation = InPipelineData->MoveData<FFrameAnimationData>(RealtimeMonoSolver->Name + TEXT(".Animation Out"));

	if (!bHeadOrientation)
	{
		Animation.Pose = FTransform(FRotator(0, 90, 0));
	}

	bIsNeutralFrame = InPipelineData->GetData<bool>(NeutralFrame->Name + TEXT(".Neutral Frame Out"));
	if (bIsNeutralFrame)
	{
		VideoBaseLiveLinkSubjectSettings->FocalLength = InPipelineData->GetData<float>(RealtimeMonoSolver->Name + TEXT(".Focal Length Out"));
	}

	HeadPoseMode = bHeadTranslation ? 1 : 0;

	HeadControlSwitch = (bHeadOrientation || bHeadTranslation) ? 1 : 0;

	const double CurrentSampleTime = InPipelineData->GetData<double>(VideoSource->Name + TEXT(".UE Image Sample Time Out"));

	if (InPipelineData->GetFrameNumber() == 0)
	{
		StartSceneTime = FApp::GetCurrentFrameTime().GetValue().AsSeconds();
		StartSampleTime = CurrentSampleTime;
	}

	// The frame rate used here is quite arbitrary. Its only used to convert a time to a frame number (with sub frame) and then back again so any rate will do
	FFrameRate FrameRate(1, 1);

	SceneTime = FQualifiedFrameTime(FrameRate.AsFrameTime(StartSceneTime + (CurrentSampleTime - StartSampleTime)), FrameRate);

	// Latency timestamps
	Timestamps.Reset();
	Timestamps.Add(TEXT("Sample Timestamp"), CurrentSampleTime);
	Timestamps.Add(TEXT("Processing Start"), InPipelineData->GetMarkerEndTime(VideoSource->Name));
	Timestamps.Add(TEXT("Processing End"), FDateTime::Now().GetTimeOfDay().GetTotalSeconds());
}

void FMetaHumanVideoBaseLiveLinkSubject::AddVideoSample(FVideoSample&& InVideoSample)
{
	UE::MetaHuman::Pipeline::FVideoSourceNode::FVideoSample PipelineVideoSample;

	PipelineVideoSample.Image.Width = InVideoSample.Width;
	PipelineVideoSample.Image.Height = InVideoSample.Height;
	PipelineVideoSample.Image.Data = MoveTemp(InVideoSample.Data);
	PipelineVideoSample.Time = InVideoSample.Time;

	VideoSource->AddVideoSample(MoveTemp(PipelineVideoSample));
}

void FMetaHumanVideoBaseLiveLinkSubject::SetError(const FString& InErrorMessage)
{
	VideoSource->SetError(InErrorMessage);
}
