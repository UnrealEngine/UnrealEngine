// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCalibrationPreProcessorWorker.h"

#include "MetaHumanLiveLinkSourceTypes.h"

FMetaHumanCalibrationPreProcessorWorker::FMetaHumanCalibrationPreProcessorWorker(const TArray<FName>& InProperties, const float InAlpha, const TArray<float>& InNeutralFrame, const FOnNeutralFrameCaptured InOnNeutralFrameCaptured)
	: Calibration(InProperties, InNeutralFrame, InAlpha)
	, OnNeutralFrameCaptured(InOnNeutralFrameCaptured)
{
}

TSubclassOf<ULiveLinkRole> FMetaHumanCalibrationPreProcessorWorker::GetRole() const
{
	return UMetaHumanLiveLinkSourceRole::StaticClass();
}

bool FMetaHumanCalibrationPreProcessorWorker::PreProcessFrame(const FLiveLinkStaticDataStruct& InStaticData, FLiveLinkFrameDataStruct& InOutFrame)
{
	const FMetaHumanLiveLinkSourceStaticData& MetaHumanStaticData = *InStaticData.Cast<FMetaHumanLiveLinkSourceStaticData>();
	FMetaHumanLiveLinkSourceFrameData& MetaHumanFrameData = *InOutFrame.Cast<FMetaHumanLiveLinkSourceFrameData>();
	
	if (bCaptureNeutralFrame)
	{
		const TArray<float>& NeutralFrame = MetaHumanFrameData.PropertyValues;
		Calibration.SetNeutralFrame(NeutralFrame);
		OnNeutralFrameCaptured.ExecuteIfBound(NeutralFrame);
		bCaptureNeutralFrame = false;
	}
	
	return Calibration.ProcessFrame(MetaHumanStaticData.PropertyNames, MetaHumanFrameData.PropertyValues);
}

void FMetaHumanCalibrationPreProcessorWorker::SetProperties(const TArray<FName>& InProperties)
{
	Calibration.SetProperties(InProperties);
}

void FMetaHumanCalibrationPreProcessorWorker::SetAlpha(const float InAlpha)
{
	Calibration.SetAlpha(InAlpha);
}

void FMetaHumanCalibrationPreProcessorWorker::CaptureNeutralFrame()
{
	bCaptureNeutralFrame = true;
}

void FMetaHumanCalibrationPreProcessorWorker::SetNeutralFrame(const TArray<float>& InNeutralFrame)
{
	Calibration.SetNeutralFrame(InNeutralFrame);
}
