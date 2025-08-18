// Copyright Epic Games, Inc. All Rights Reserved.

#include "TimecodeRegressionRecordSetup.h"

#include "CatchupFixedRateCustomTimeStep.h"
#include "ClassViewerFilter.h"
#include "Engine/Engine.h"
#include "Engine/EngineCustomTimeStep.h"
#include "Estimation/TimecodeRegressionProvider.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Misc/CoreDelegates.h"
#include "Recorder/TakeRecorderSubsystem.h"
#include "TimecodeNotifications.h"
#include "UObject/Package.h"

namespace UE::TakeRecorder
{
namespace Private
{
/** @return The timecode estimator instance we'll use to estimate timecode - effectively handling any engine hitches. */
static UTimecodeRegressionProvider* CreateTimecodeEstimator(UTimecodeProvider* InActualImplementation, float InRegressionFramesInSeconds)
{
	UTimecodeRegressionProvider* TimecodeRegression = NewObject<UTimecodeRegressionProvider>(GetTransientPackage());
	TimecodeRegression->SetTimecodeImplementation(InActualImplementation);
	
	// How many frames do we need to sample?
	// E.g. if FrameRate is 60 FPS of 60 frames, then Numerator = 60 meaning 60 / 1 = 60. We want
	const FFrameRate FrameRate = GEngine->GetEngineSubsystem<UTakeRecorderSubsystem>()->GetFrameRate();
	TimecodeRegression->NumSampledFrames = FrameRate.Denominator == 0
		? 1 : InRegressionFramesInSeconds * FrameRate.Numerator / FrameRate.Denominator;
	
	return TimecodeRegression;
}
}

FTimecodeEstimationSetupResult FTimecodeRegressionRecordSetup::SetupEngineEnvironmentForRecording(float InRegressionFramesInSeconds)
{
	FTimecodeEstimationSetupResult Result;
	
	UTimecodeProvider* CurrentTimecodeProvider = GEngine ? GEngine->GetTimecodeProvider() : nullptr;
	if (!CurrentTimecodeProvider)
	{
		return Result;
	}

	UEngineCustomTimeStep* PreexistingTimestep = GEngine->GetCustomTimeStep();
	if (PreexistingTimestep && !UTimecodeRegressionProvider::SupportsTimestep(PreexistingTimestep))
	{
		ShowIncompatibleTimestepNotification(PreexistingTimestep);
		return Result;
	}

	UTimecodeRegressionProvider* Estimator = Private::CreateTimecodeEstimator(CurrentTimecodeProvider, InRegressionFramesInSeconds);
	if (PreexistingTimestep)
	{
		// Use pre-configured custom timestep
		RecordData.Emplace(Estimator);
	}
	else if (UEngineCustomTimeStep* DefaultTimestep = AskUserToCreateFallbackTimestep())
	{
		// There was no pre-configured custom timestep... clean it up when recording finishes.
		RecordData.Emplace(DefaultTimestep, Estimator);
	}

	Result.Estimator = Estimator;
	return Result;
}
}