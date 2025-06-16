// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanPipelineAudioSourceNode.h"



namespace UE::MetaHuman::Pipeline
{

FAudioSourceNode::FAudioSourceNode(const FString& InName) : FNode("AudioSource", InName)
{
	Pins.Add(FPin("Audio Out", EPinDirection::Output, EPinType::Audio));
	Pins.Add(FPin("Audio Sample Time Out", EPinDirection::Output, EPinType::QualifiedFrameTime));
	Pins.Add(FPin("Dropped Frame Out", EPinDirection::Output, EPinType::Int));
	Pins.Add(FPin("Audio Sample Time Source Out", EPinDirection::Output, EPinType::Int));
	Pins.Add(FPin("Capture FPS", EPinDirection::Output, EPinType::Float));
}

bool FAudioSourceNode::Process(const TSharedPtr<FPipelineData>& InPipelineData)
{
	FAudioDataType Audio;
	FQualifiedFrameTime AudioSampleTime;
	FMetaHumanLocalLiveLinkSubject::ETimeSource AudioSampleTimeSource = FMetaHumanLocalLiveLinkSubject::ETimeSource::NotSet;
	int32 NumDroppedFrames = -1;
	float FPSCopy = -1;

	int32 NumSamples = 0;

	while (NumSamples == 0)
	{ 
		if (*bAbort)
		{
			return false;
		}

		{
			FScopeLock Lock(&Mutex);

			NumSamples = AudioSamples.Num();
			FPSCopy = FPS;

			if (!ErrorMessage.IsEmpty())
			{
				InPipelineData->SetErrorNodeCode(ErrorCode::GeneralError);
				InPipelineData->SetErrorNodeMessage(ErrorMessage);

				return false;
			}
		}

		if (NumSamples == 0)
		{
			FPlatformProcess::Sleep(0.001f);
		}
	}

	if (NumSamples == 0)
	{
		return false;
	}
	else
	{
		NumDroppedFrames = 0; // Dont drop any audio frames right now. Could add in future and makes the audio and video interfaces more common.

		FScopeLock Lock(&Mutex);

		Audio = MoveTemp(AudioSamples[0].Audio);
		AudioSampleTime = AudioSamples[0].Time;
		AudioSampleTimeSource = AudioSamples[0].TimeSource;

		AudioSamples.RemoveAt(0);
	}

	InPipelineData->SetData<FAudioDataType>(Pins[0], MoveTemp(Audio));
	InPipelineData->SetData<FQualifiedFrameTime>(Pins[1], AudioSampleTime);
	InPipelineData->SetData<int32>(Pins[2], NumDroppedFrames);
	InPipelineData->SetData<int32>(Pins[3], static_cast<uint8>(AudioSampleTimeSource));
	InPipelineData->SetData<float>(Pins[4], FPSCopy);

	return true;
}

bool FAudioSourceNode::End(const TSharedPtr<FPipelineData>& InPipelineData)
{
	FScopeLock Lock(&Mutex);

	AudioSamples.Reset();
	ErrorMessage = "";

	return true;
}

void FAudioSourceNode::AddAudioSample(FAudioSample&& InAudioSample)
{
	double Now = FPlatformTime::Seconds();

	if (FPSCount == 0)
	{
		FPSStart = Now;
	}

	FPSCount++;

	FScopeLock Lock(&Mutex);

	if (Now - FPSStart > 2)
	{
		FPS = (FPSCount - 1) / (Now - FPSStart);
		FPSCount = 0;
	}

	AudioSamples.Add(MoveTemp(InAudioSample));
}

void FAudioSourceNode::SetError(const FString& InErrorMessage)
{
	FScopeLock Lock(&Mutex);

	ErrorMessage = InErrorMessage;
}

}