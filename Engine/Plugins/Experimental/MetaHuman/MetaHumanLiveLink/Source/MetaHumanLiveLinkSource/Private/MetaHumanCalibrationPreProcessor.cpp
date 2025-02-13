// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCalibrationPreProcessor.h"

#include "MetaHumanLiveLinkSourceTypes.h"

#include "MetaHumanCalibrationPreProcessorWorker.h"

#include "MetaHumanRealtimeCalibration.h"

UMetaHumanCalibrationPreProcessor::UMetaHumanCalibrationPreProcessor()
{
	Properties = FMetaHumanRealtimeCalibration::GetDefaultProperties();
}

#if WITH_EDITOR

void UMetaHumanCalibrationPreProcessor::PostEditChangeChainProperty(struct FPropertyChangedChainEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeChainProperty(InPropertyChangedEvent);
	
	const FProperty* Property = InPropertyChangedEvent.Property;

	if (!Worker.IsValid() || Property == nullptr)
	{
		return;
	}

	if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCalibrationPreProcessor, Properties))
	{
		Worker->SetProperties(Properties);
	}
	else if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCalibrationPreProcessor, Alpha))
	{
		Worker->SetAlpha(Alpha);
	}
	else if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCalibrationPreProcessor, bCaptureNeutralFrame))
	{
		Worker->CaptureNeutralFrame();
		bCaptureNeutralFrame = false;
	}
	else if (Property->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanCalibrationPreProcessor, NeutralFrame))
	{
		Worker->SetNeutralFrame(NeutralFrame);
	}
}

#endif // WITH_EDITOR

TSubclassOf<ULiveLinkRole> UMetaHumanCalibrationPreProcessor::GetRole() const
{
	return UMetaHumanLiveLinkSourceRole::StaticClass();
}

ULiveLinkFramePreProcessor::FWorkerSharedPtr UMetaHumanCalibrationPreProcessor::FetchWorker()
{
	if (!Worker.IsValid())
	{
		// We want to store the captured neutral frame when serialising the pre-processor for use in presets.
		// However, the frame data is only supplied to the worker class, so we need to be informed when
		// a neutral frame has been captured via a delegate.
		Worker = MakeShared<FMetaHumanCalibrationPreProcessorWorker>(Properties, Alpha, NeutralFrame, FOnNeutralFrameCaptured::CreateLambda([this](const TArray<float>& InNeutralFrame)
		{
			NeutralFrame = InNeutralFrame;
		}));
	}

	return Worker;
}