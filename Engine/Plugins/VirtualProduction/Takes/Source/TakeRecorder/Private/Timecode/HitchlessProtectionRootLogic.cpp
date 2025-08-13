// Copyright Epic Games, Inc. All Rights Reserved.

#include "HitchlessProtectionRootLogic.h"

#include "Recorder/TakeRecorderSubsystem.h"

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

static TAutoConsoleVariable<bool> CVarTestWithSource(
	TEXT("Dominik.TestWithSource"),
	true,
	TEXT("When using linear regression to predict timecode, how many seconds worth of frames to sample.")
);
}
	
FHitchlessProtectionRootLogic::FHitchlessProtectionRootLogic()
{
	if (IsEngineStartupModuleLoadingComplete())
	{
		SetupTakeRecorderDelegates();
	}
	else
	{
		FCoreDelegates::OnPostEngineInit.AddRaw(this, &FHitchlessProtectionRootLogic::SetupTakeRecorderDelegates);
	}
}

FHitchlessProtectionRootLogic::~FHitchlessProtectionRootLogic()
{
	FCoreDelegates::OnPostEngineInit.RemoveAll(this);

	if (UTakeRecorderSubsystem* TakeRecorderSubsystem = GEngine ? GEngine->GetEngineSubsystem<UTakeRecorderSubsystem>() : nullptr)
	{
		TakeRecorderSubsystem->GetOnRecordingInitializedEvent().RemoveAll(this);
		TakeRecorderSubsystem->GetOnRecordingFinishedEvent().RemoveAll(this);
		TakeRecorderSubsystem->GetOnRecordingCancelledEvent().RemoveAll(this);
	}
}

void FHitchlessProtectionRootLogic::SetupTakeRecorderDelegates()
{
	UTakeRecorderSubsystem* TakeRecorderSubsystem = GEngine ? GEngine->GetEngineSubsystem<UTakeRecorderSubsystem>() : nullptr;
	if (ensure(TakeRecorderSubsystem))
	{
		TakeRecorderSubsystem->GetOnRecordingInitializedEvent().AddRaw(this, &FHitchlessProtectionRootLogic::OnInitializeRecording);
		TakeRecorderSubsystem->GetOnRecordingFinishedEvent().AddRaw(this, &FHitchlessProtectionRootLogic::OnFinishRecording);
		TakeRecorderSubsystem->GetOnRecordingCancelledEvent().AddRaw(this, &FHitchlessProtectionRootLogic::OnCancelRecording);
	}
}

void FHitchlessProtectionRootLogic::OnInitializeRecording(UTakeRecorder* TakeRecorder)
{
	if (!Private::CVarEnableHitchlessTimecodeProvider.GetValueOnAnyThread())
	{
		return;
	}

	const TOptional<TNonNullPtr<UTimecodeProvider>> UnderlyingTimecodeProvider = TimecodeRegressionRecording.SetupEngineEnvironmentForRecording(
		Private::CVarTimecodeLinearRegressionSeconds.GetValueOnAnyThread()
		);
	if (!UnderlyingTimecodeProvider)
	{
		return;
	}
	
	RecordingState.Emplace(*UnderlyingTimecodeProvider, TakeRecorder);
}

void FHitchlessProtectionRootLogic::OnFinishRecording(UTakeRecorder* TakeRecorder)
{
	CleanupRecording();
}

void FHitchlessProtectionRootLogic::OnCancelRecording(UTakeRecorder* TakeRecorder)
{
	CleanupRecording(); 
}

void FHitchlessProtectionRootLogic::CleanupRecording()
{
	RecordingState.Reset();
	TimecodeRegressionRecording.CleanupRecording();
}
}
