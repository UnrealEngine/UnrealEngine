// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

#include "Containers/Map.h"
#include "Async/Monitor.h"

#include "MetaHumanStereoCalibrator.h"

class FMetaHumanCalibrationPatternDetector
{
public:

	using FDetectedFrame = TMap<FString, TArray<FVector2D>>;
	using FDetectedFrames = TArray<FDetectedFrame>;

	FMetaHumanCalibrationPatternDetector(TWeakPtr<UE::Wrappers::FMetaHumanStereoCalibrator> InStereoCalibrator);

	void DetectPatterns(const TPair<FString, FString>& InCameraNames,
						const TPair<TArray<FString>, TArray<FString>>& InFilteredFrames,
						float InSharpnessThreshold);

	void DetectPattern(const TPair<FString, FString>& InCameraNames,
					   const TPair<FString, FString>& InFramePath,
					   float InSharpnessThreshold);

	FDetectedFrames GetDetectedFrames() const;
	int32 NumOfDetectedFrames() const;

private:

	TOptional<FDetectedFrame> DetectPattern_Private(const TPair<FString, FString>& InCameraNames,
													const TPair<FString, FString>& InFramePath,
													float InSharpnessThreshold);

	TWeakPtr<UE::Wrappers::FMetaHumanStereoCalibrator> StereoCalibrator;

	mutable UE::CaptureManager::TMonitor<FDetectedFrames> DetectedFrames;
};