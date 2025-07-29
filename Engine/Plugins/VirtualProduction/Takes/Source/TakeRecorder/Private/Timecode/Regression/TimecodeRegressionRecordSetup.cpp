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
static TAutoConsoleVariable<bool> CVarEnableHitchlessTimecodeProvider(
	TEXT("TakeRecorder.EnableHitchlessTimecode"),
	false,
	TEXT("If true, we'll try to handle engine hitching. This requires that the UEngineCustomTimestep implements the IClockedTimeStep interface.")
	);
static TAutoConsoleVariable<float> CVarTimecodeLinearRegressionSeconds(
	TEXT("TakeRecorder.TimecodeLinearRegressionSeconds"),
	1.0f,
	TEXT("When using linear regression to predict timecode, how many seconds worth of frames to sample.")
	);

/** @return The timecode estimator instance we'll use to estimate timecode - effectively handling any engine hitches. */
static UTimecodeRegressionProvider* CreateTimecodeEstimator(UTimecodeProvider* InActualImplementation)
{
	UTimecodeRegressionProvider* TimecodeRegression = NewObject<UTimecodeRegressionProvider>(GetTransientPackage());
	TimecodeRegression->SetTimecodeImplementation(InActualImplementation);
	
	// How many frames do we need to sample?
	// E.g. if FrameRate is 60 FPS of 60 frames, then Numerator = 60 meaning 60 / 1 = 60. We want
	const FFrameRate FrameRate = GEngine->GetEngineSubsystem<UTakeRecorderSubsystem>()->GetFrameRate();
	TimecodeRegression->NumSampledFrames = FrameRate.Denominator == 0
		? 1 : CVarTimecodeLinearRegressionSeconds.GetValueOnAnyThread() * FrameRate.Numerator / FrameRate.Denominator;
	
	return TimecodeRegression;
}
}
	
FTimecodeRegressionRecordSetup::FTimecodeRegressionRecordSetup()
{
	if (IsEngineStartupModuleLoadingComplete())
	{
		OnPostEngineInit();
	}
	else
	{
		FCoreDelegates::OnPostEngineInit.AddRaw(this, &FTimecodeRegressionRecordSetup::OnPostEngineInit);
	}
}

FTimecodeRegressionRecordSetup::~FTimecodeRegressionRecordSetup()
{
	FCoreDelegates::OnPostEngineInit.RemoveAll(this);
	
	CleanUp();
}

void FTimecodeRegressionRecordSetup::OnPostEngineInit()
{
	UTakeRecorderSubsystem* TakeRecorderSubsystem = GEngine ? GEngine->GetEngineSubsystem<UTakeRecorderSubsystem>() : nullptr;
	if (ensure(TakeRecorderSubsystem))
	{
		TakeRecorderSubsystem->GetOnRecordingInitializedEvent().AddRaw(this, &FTimecodeRegressionRecordSetup::OnInitializeRecording);
		TakeRecorderSubsystem->GetOnRecordingFinishedEvent().AddRaw(this, &FTimecodeRegressionRecordSetup::OnFinishRecording);
		TakeRecorderSubsystem->GetOnRecordingCancelledEvent().AddRaw(this, &FTimecodeRegressionRecordSetup::OnCancelRecording);
	}
}

void FTimecodeRegressionRecordSetup::CleanUp()
{
	if (UTakeRecorderSubsystem* TakeRecorderSubsystem = GEngine ? GEngine->GetEngineSubsystem<UTakeRecorderSubsystem>() : nullptr)
	{
		TakeRecorderSubsystem->GetOnRecordingInitializedEvent().RemoveAll(this);
		TakeRecorderSubsystem->GetOnRecordingFinishedEvent().RemoveAll(this);
		TakeRecorderSubsystem->GetOnRecordingCancelledEvent().RemoveAll(this);
		
		RecordData.Reset();
	}
}

void FTimecodeRegressionRecordSetup::SetupEngineEnvironmentForRecording()
{
	UTimecodeProvider* CurrentTimecodeProvider = GEngine ? GEngine->GetTimecodeProvider() : nullptr;
	if (!Private::CVarEnableHitchlessTimecodeProvider.GetValueOnAnyThread()
		|| !CurrentTimecodeProvider)
	{
		return;
	}

	UEngineCustomTimeStep* PreexistingTimestep = GEngine->GetCustomTimeStep();
	if (PreexistingTimestep && !UTimecodeRegressionProvider::SupportsTimestep(PreexistingTimestep))
	{
		ShowIncompatibleTimestepNotification(PreexistingTimestep);
		return;
	}

	if (PreexistingTimestep)
	{
		// Use pre-configured custom timestep
		RecordData.Emplace(Private::CreateTimecodeEstimator(CurrentTimecodeProvider));
	}
	else if (UEngineCustomTimeStep* DefaultTimestep = AskUserToCreateFallbackTimestep())
	{
		// There was no pre-configured custom timestep... clean it up when recording finishes.
		RecordData.Emplace(DefaultTimestep, Private::CreateTimecodeEstimator(CurrentTimecodeProvider));
	}
}


}

#undef LOCTEXT_NAMESPACE