// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanAudioBaseLiveLinkSubject.h"

#include "MetaHumanPipelineAudioSourceNode.h"
#include "Nodes/RealtimeSpeechToAnimNode.h"
#include "Nodes/AudioUtilNodes.h"

#include "Misc/App.h"

DEFINE_LOG_CATEGORY_STATIC(LogMetaHumanAudioBaseLiveLinkSourceProcessing, Log, All);



FMetaHumanAudioBaseLiveLinkSubject::FMetaHumanAudioBaseLiveLinkSubject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UMetaHumanAudioBaseLiveLinkSubjectSettings* InSettings) : FMetaHumanMediaSamplerLiveLinkSubject(InLiveLinkClient, InSourceGuid, InSubjectName, InSettings)
{
	// Create pipeline

	AudioSource = MakeShared<UE::MetaHuman::Pipeline::FAudioSourceNode>("MediaPlayer");

	TSharedPtr<UE::MetaHuman::Pipeline::FAudioConvertNode> Convert = MakeShared<UE::MetaHuman::Pipeline::FAudioConvertNode>("Convert");
	Convert->NumChannels = 1;
	Convert->SampleRate = 16000;

	RealtimeAudioSolver = MakeShared<UE::MetaHuman::Pipeline::FRealtimeSpeechToAnimNode>("RealtimeAudioSolver");
	if (!RealtimeAudioSolver->LoadModels())
	{
		UE_LOG(LogMetaHumanAudioBaseLiveLinkSourceProcessing, Warning, TEXT("Failed to load realtime model"));
	}

	Pipeline.AddNode(AudioSource);
	Pipeline.AddNode(Convert);
	Pipeline.AddNode(RealtimeAudioSolver);

	Pipeline.MakeConnection(AudioSource, Convert);
	Pipeline.MakeConnection(Convert, RealtimeAudioSolver);
}

void FMetaHumanAudioBaseLiveLinkSubject::ExtractPipelineData(TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData)
{
	Animation = InPipelineData->MoveData<FFrameAnimationData>(RealtimeAudioSolver->Name + TEXT(".Animation Out"));

	const double CurrentSampleTime = InPipelineData->GetData<double>(AudioSource->Name + TEXT(".Audio Sample Time Out"));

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
	Timestamps.Add(TEXT("Processing Start"), InPipelineData->GetMarkerEndTime(AudioSource->Name));
	Timestamps.Add(TEXT("Processing End"), FDateTime::Now().GetTimeOfDay().GetTotalSeconds());
}

void FMetaHumanAudioBaseLiveLinkSubject::AddAudioSample(FAudioSample&& InAudioSample)
{
	UE::MetaHuman::Pipeline::FAudioSourceNode::FAudioSample PipelineAudioSample;

	PipelineAudioSample.Audio.NumChannels = InAudioSample.NumChannels;
	PipelineAudioSample.Audio.SampleRate = InAudioSample.SampleRate;
	PipelineAudioSample.Audio.NumSamples = InAudioSample.NumSamples;
	PipelineAudioSample.Audio.Data = MoveTemp(InAudioSample.Data);
	PipelineAudioSample.Time = InAudioSample.Time;

	AudioSource->AddAudioSample(MoveTemp(PipelineAudioSample));
}

void FMetaHumanAudioBaseLiveLinkSubject::SetError(const FString& InErrorMessage)
{
	AudioSource->SetError(InErrorMessage);
}
