// Copyright Epic Games, Inc. All Rights Reserved.

#include "Pipeline/Pipeline.h"
#include "Nodes/AudioUtilNodes.h"
#include "Nodes/RealtimeSpeechToAnimNode.h"



// AudioExample3 runs the processing pipeline directly to perform an audio to animation workflow
// It does not involve the use of Live Link.

void AudioExample3FrameComplete(TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData)
{
	// Get animation data
	FFrameAnimationData Animation = InPipelineData->MoveData<FFrameAnimationData>(TEXT("RealtimeAudioSolver.Animation Out"));

	// Dump out jaw control value
	UE_LOG(LogTemp, Warning, TEXT("Processed frame %i - Control value %f"), InPipelineData->GetFrameNumber(), Animation.AnimationData.Contains("CTRL_expressions_jawOpen") ? Animation.AnimationData["CTRL_expressions_jawOpen"] : 0);
}

void AudioExample3ProcessComplete(TSharedPtr<UE::MetaHuman::Pipeline::FPipelineData> InPipelineData)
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

void AudioExample3Run()
{
	USoundWave* SoundWave = LoadObject<USoundWave>(nullptr, TEXT("/MetaHuman/TestData/Audio/I_Am_MetaHuman.I_Am_MetaHuman"));
	check(SoundWave);

	// Create processing pipeline

	UE::MetaHuman::Pipeline::FPipeline Pipeline;

	// A node to read audio from a USoundWave.
	TSharedPtr<UE::MetaHuman::Pipeline::FAudioLoadNode> AudioSource = Pipeline.MakeNode<UE::MetaHuman::Pipeline::FAudioLoadNode>("Audio Source");
	AudioSource->Load(SoundWave);

	// A node to resample audio - realtime audio solver requires single channel 16kHz sample rate
	TSharedPtr<UE::MetaHuman::Pipeline::FAudioConvertNode> Convert = Pipeline.MakeNode<UE::MetaHuman::Pipeline::FAudioConvertNode>("Convert");
	Convert->NumChannels = 1;
	Convert->SampleRate = 16000;

	// A node to perform audio to animation solve
	TSharedPtr<UE::MetaHuman::Pipeline::FRealtimeSpeechToAnimNode> RealtimeAudioSolver = Pipeline.MakeNode<UE::MetaHuman::Pipeline::FRealtimeSpeechToAnimNode>("RealtimeAudioSolver");
	if (!RealtimeAudioSolver->LoadModels())
	{
		UE_LOG(LogTemp, Warning, TEXT("Failed to load realtime model"));
	}

	// Connect the audio source to the resampler, then the resampler to the solver
	Pipeline.MakeConnection(AudioSource, Convert);
	Pipeline.MakeConnection(Convert, RealtimeAudioSolver);

	// Run the pipeline
	UE::MetaHuman::Pipeline::FFrameComplete OnFrameComplete;
	OnFrameComplete.AddStatic(&AudioExample3FrameComplete);

	UE::MetaHuman::Pipeline::FProcessComplete OnProcessComplete;
	OnProcessComplete.AddStatic(&AudioExample3ProcessComplete);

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
