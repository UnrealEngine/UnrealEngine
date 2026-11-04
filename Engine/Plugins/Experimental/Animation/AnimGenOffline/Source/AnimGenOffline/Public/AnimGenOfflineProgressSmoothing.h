// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

namespace UE::AnimGenOffline
{
	// Extrapolates sparse worker reports by at most one reported step between updates.
	struct FAnimGenOfflineProgressSmoothing
	{
		ANIMGENOFFLINE_API float Update(float ReportedProgress, uint64 JobSerial, double CurrentTimeSeconds);
		ANIMGENOFFLINE_API void Reset();

	private:
		bool bProgressSmoothingActive = false;
		uint64 LastProgressJobSerial = 0;
		float LastReportedProgress = 0.0f;
		float LastReportedProgressStep = 0.0f;
		float ProgressPerSecond = 0.0f;
		float DisplayedProgress = 0.0f;
		double LastReportedTimeSeconds = 0.0;
	};
}
