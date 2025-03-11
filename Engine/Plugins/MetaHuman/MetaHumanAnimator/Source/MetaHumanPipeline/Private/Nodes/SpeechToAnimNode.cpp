// Copyright Epic Games, Inc. All Rights Reserved.

#include "Nodes/SpeechToAnimNode.h"
#include "Templates/UniquePtr.h"
#include "GuiToRawControlsUtils.h"

#if WITH_EDITOR

namespace UE::MetaHuman::Pipeline
{

bool FSpeechToAnimNode::LoadModels()
{
	Speech2Face = FSpeech2Face::Create();
	return Speech2Face.Get() != nullptr;
}

bool FSpeechToAnimNode::LoadModels(const FAudioDrivenAnimationModels& InAudioDrivenAnimationModels)
{
	Speech2Face = FSpeech2Face::Create(InAudioDrivenAnimationModels);
	return Speech2Face.Get() != nullptr;
}

FSpeechToAnimNode::FSpeechToAnimNode(const FString& InName) : FSpeechToAnimNode("SpeechToAnim", InName)
{
}

FSpeechToAnimNode::FSpeechToAnimNode(const FString& InTypeName, const FString& InName) : FNode(InTypeName, InName)
{
	Pins.Add(FPin("Animation Out", EPinDirection::Output, EPinType::Animation));
}

FSpeechToAnimNode::~FSpeechToAnimNode() = default;

void FSpeechToAnimNode::CancelModelSolve()
{
	bCancelStart = true;
}

bool FSpeechToAnimNode::Start(const TSharedPtr<FPipelineData>& InPipelineData)
{
	Animation.Reset();
	bCancelStart = false;

	if (!Speech2Face.Get())
	{
		InPipelineData->SetErrorNodeCode(ErrorCode::FailedToInitialize);
		InPipelineData->SetErrorNodeMessage("Speech to anim models are not loaded");
		return false;
	}

	if (Audio.IsValid())
	{
		if (AudioChannelIndex >= static_cast<uint32>(Audio->NumChannels))
		{
			InPipelineData->SetErrorNodeCode(ErrorCode::InvalidChannelIndex);
			InPipelineData->SetErrorNodeMessage(FString::Printf(TEXT("Channel index %d invalid for selected audio (%d channels)"), AudioChannelIndex, Audio->NumChannels));
			return false;
		}

		FSpeech2Face::FAudioParams AudioParams(Audio, OffsetSec, bDownmixChannels, AudioChannelIndex);

		// Solve for face animation
		if (!Speech2Face->GenerateFaceAnimation(AudioParams, FrameRate, bGenerateBlinks, [this] { return bCancelStart; }, Animation))
		{
			InPipelineData->SetErrorNodeCode(ErrorCode::FailedToSolveSpeechToAnimation);
			InPipelineData->SetErrorNodeMessage("Failed to solve speech to animation");
			return false;
		}

		int32 AudioLength = Audio->GetDuration() * FrameRate;
		while (Animation.Num() < AudioLength)
		{
			Animation.Add(TMap<FString, float>());
		}

		for (int32 Frame = 0; Frame < Animation.Num(); ++Frame)
		{
			TMap<FString, float>& AnimationFrame = Animation[Frame];
			if (AnimationFrame.IsEmpty()) // Skip padded empty frames
			{
				continue;
			}

			FString ErrorMsg;
			if (!PreConversionModifyUiControls(AnimationFrame, ErrorMsg))
			{
				InPipelineData->SetErrorNodeCode(ErrorCode::FailedToModifyUiControls);
				InPipelineData->SetErrorNodeMessage(ErrorMsg);
				return false;
			}

			// Convert solve controls to rig controls
			AnimationFrame = GuiToRawControlsUtils::ConvertGuiToRawControls(AnimationFrame);

			if (!PostConversionModifyRawControls(AnimationFrame, ErrorMsg))
			{
				InPipelineData->SetErrorNodeCode(ErrorCode::FailedToModifyRawControls);
				InPipelineData->SetErrorNodeMessage(ErrorMsg);
				return false;
			}
		}

		return true;
	}
	else
	{
		InPipelineData->SetErrorNodeCode(ErrorCode::InvalidAudio);
		InPipelineData->SetErrorNodeMessage("Invalid audio");
		return false;
	}
}

bool FSpeechToAnimNode::Process(const TSharedPtr<FPipelineData>& InPipelineData)
{
	int32 InternalFrameIndex = InPipelineData->GetFrameNumber() - ProcessingStartFrameOffset;

	if (InternalFrameIndex < Animation.Num())
	{
		FFrameAnimationData AnimationData;
		AnimationData.AudioProcessingMode = EAudioProcessingMode::FullFace;
		AnimationData.AnimationData = MoveTemp(Animation[InternalFrameIndex]);
		
		InPipelineData->SetData<FFrameAnimationData>(Pins[0], MoveTemp(AnimationData));

		return true;
	}
	else
	{
		InPipelineData->SetErrorNodeCode(ErrorCode::InvalidFrame);
		InPipelineData->SetErrorNodeMessage("Invalid frame");
		return false;
	}
}

bool FSpeechToAnimNode::End(const TSharedPtr<FPipelineData>& InPipelineData)
{
	Animation.Reset();

	return true;
}

bool FSpeechToAnimNode::PreConversionModifyUiControls(TMap<FString, float>& InOutAnimationFrame, FString& OutErrorMsg)
{
	// clamp tongue ui control
	if (bClampTongueInOut)
	{
		const FString TongueInOutCtrl = FString("CTRL_C_tongue_inOut.ty");
		if (InOutAnimationFrame.Contains(TongueInOutCtrl))
		{
			if (InOutAnimationFrame[TongueInOutCtrl] < 0)
			{
				InOutAnimationFrame[TongueInOutCtrl] = 0;
			}
		}
		else
		{
			return false;
		}
	}
	return true;
}

}

#endif // WITH_EDITOR