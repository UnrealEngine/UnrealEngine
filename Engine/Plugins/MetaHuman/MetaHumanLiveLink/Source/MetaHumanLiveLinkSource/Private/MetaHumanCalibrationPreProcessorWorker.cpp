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
	const FMetaHumanLiveLinkSourceStaticData* MetaHumanLiveLinkSourceStaticData = InStaticData.Cast<FMetaHumanLiveLinkSourceStaticData>();
	if (!ensureMsgf(MetaHumanLiveLinkSourceStaticData, TEXT("Unexpected static data type when applying MetaHuman calibration pre-processor")))
	{
		return false;
	}

	FMetaHumanLiveLinkSourceFrameData* MetaHumanLiveLinkSourceFrameData = InOutFrame.Cast<FMetaHumanLiveLinkSourceFrameData>();
	if (!ensureMsgf(MetaHumanLiveLinkSourceFrameData, TEXT("Unexpected frame data type when applying MetaHuman calibration pre-processor")))
	{
		return false;
	}

	TArray<float>& FrameData = MetaHumanLiveLinkSourceFrameData->PropertyValues;
	
	if (bCaptureNeutralFrame)
	{
		Calibration.SetNeutralFrame(FrameData);
		OnNeutralFrameCaptured.ExecuteIfBound(FrameData);
		bCaptureNeutralFrame = false;
	}
	
	return Calibration.ProcessFrame(MetaHumanLiveLinkSourceStaticData->PropertyNames, FrameData);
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
