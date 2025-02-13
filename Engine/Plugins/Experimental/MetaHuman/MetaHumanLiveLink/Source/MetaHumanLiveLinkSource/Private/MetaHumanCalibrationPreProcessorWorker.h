// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkFramePreProcessor.h"

#include "MetaHumanRealtimeCalibration.h"

DECLARE_DELEGATE_OneParam(FOnNeutralFrameCaptured, const TArray<float>& InNeutralFrame)

class FMetaHumanCalibrationPreProcessorWorker : public ILiveLinkFramePreProcessorWorker
{
public: 
	FMetaHumanCalibrationPreProcessorWorker(const TArray<FName>& InProperties, const float InAlpha, const TArray<float>& InNeutralFrame, const FOnNeutralFrameCaptured InOnNeutralFrameCaptured);

	//~ ILiveLinkFramePreProcessorWorker interface
	
	virtual TSubclassOf<ULiveLinkRole> GetRole() const override;
	virtual bool PreProcessFrame(const FLiveLinkStaticDataStruct& InStaticData, FLiveLinkFrameDataStruct& InOutFrame) override;

	//¬ End ILiveLinkFramePreProcessorWorker interface

	void SetProperties(const TArray<FName>& InProperties);
	void SetAlpha(float InAlpha);
	void CaptureNeutralFrame();
	void SetNeutralFrame(const TArray<float>& InNeutralFrame);

private:
	FMetaHumanRealtimeCalibration Calibration;
	
	bool bCaptureNeutralFrame = false;
	const FOnNeutralFrameCaptured OnNeutralFrameCaptured;
};