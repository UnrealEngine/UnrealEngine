// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Pipeline/Node.h"
#include "Pipeline/PipelineData.h"



namespace UE::MetaHuman::Pipeline
{

class FAudioSourceNode : public FNode
{
public:

	FAudioSourceNode(const FString& InName);

	virtual bool Process(const TSharedPtr<FPipelineData>& InPipelineData) override;
	virtual bool End(const TSharedPtr<FPipelineData>& InPipelineData) override;

	enum ErrorCode
	{
		GeneralError = 0,
	};

	class FAudioSample
	{
	public:
		FAudioDataType Audio;
		double Time = 0;
	};

	void AddAudioSample(FAudioSample&& InImageSample);
	void SetError(const FString& InErrorMessage);

private:

	FCriticalSection Mutex;
	TArray<FAudioSample> AudioSamples;
	FString ErrorMessage;
};

}
