// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Pipeline/Node.h"
#include "Pipeline/PipelineData.h"

#define UE_API METAHUMANPIPELINECORE_API

namespace UE::NNE
{
	class IModelInstanceGPU;
}

namespace UE::MetaHuman::Pipeline
{

class FRealtimeSpeechToAnimNode : public FNode
{
public:

	UE_API FRealtimeSpeechToAnimNode(const FString& InName);

	UE_API virtual bool Start(const TSharedPtr<FPipelineData>& InPipelineData) override;
	UE_API virtual bool Process(const TSharedPtr<FPipelineData>& InPipelineData) override;
	UE_API virtual bool End(const TSharedPtr<FPipelineData>& InPipelineData) override;

	UE_API bool LoadModels();

	enum ErrorCode
	{
		FailedToInitialize = 0,
		UnsupportedNumberOfChannels,
		UnsupportedSampleRate,
		FailedToRun,
	};

private:

	TSharedPtr<UE::NNE::IModelInstanceGPU> Model = nullptr;

	TArray<float> AudioBuffer;
	TArray<float> CurveValues;
	TArray<float> KalmanBuffer;

	TArray<float> InputBuffer;
	TArray<float> FrameBuffer;

	FFrameAnimationData AnimOut;
};

}

#undef UE_API
