// Copyright Epic Games, Inc. All Rights Reserved.

#include "TimeManagement/DisplayClusterTimeManagementFacade.h"


namespace UE::nDisplay::TimeManagement
{
	FFrameRateDetectionDelegate& FDisplayClusterTimeManagementFacade::GetFrameRateDetectionDelegate(EFrameRateDetectorType Type)
	{
		switch (Type)
		{
		case EFrameRateDetectorType::GPU:
			return FrameRateProvider_GPU;

		case EFrameRateDetectorType::Media:
			return FrameRateProvider_Media;

		default:
			// Fallback path; should never be called.
			verifyf(false, TEXT("Unsupported EFrameRateDetectorType value: %u"), static_cast<uint8>(Type));
			return FrameRateProvider_GPU;
		}
	}
}
