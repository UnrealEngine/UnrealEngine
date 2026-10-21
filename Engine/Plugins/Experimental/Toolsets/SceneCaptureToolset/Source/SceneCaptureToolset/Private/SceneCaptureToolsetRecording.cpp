// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneCaptureToolset.h"

#include "Recording/SceneCaptureRecorder.h"
#include "SceneCaptureErrors.h"
#include "SceneCaptureRecordingTypes.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

FSceneCaptureRecordingStatus USceneCaptureToolset::StartViewportRecording(const FSceneCaptureRecordingOptions& Options)
{
	FSceneCaptureRecordingStatus Status;
	FString Error;
	if (!UE::SceneCaptureToolset::Recording::FSceneCaptureRecorder::Get().Start(Options, {}, Status, Error))
	{
		UE::SceneCaptureToolset::RaiseCaptureError(FString::Printf(TEXT("StartViewportRecording: %s"), *Error));
		return FSceneCaptureRecordingStatus();
	}
	return Status;
}

UToolCallAsyncResultSceneCaptureRecording* USceneCaptureToolset::StopViewportRecording(const FString& RecordingId)
{
	UToolCallAsyncResultSceneCaptureRecording* Result = NewObject<UToolCallAsyncResultSceneCaptureRecording>();
	UE::SceneCaptureToolset::Recording::FSceneCaptureRecorder::Get().Stop(RecordingId, Result);
	return Result;
}

UToolCallAsyncResultSceneCaptureRecording* USceneCaptureToolset::RecordViewport(const FSceneCaptureRecordingOptions& Options, float DurationSeconds)
{
	UToolCallAsyncResultSceneCaptureRecording* Result = NewObject<UToolCallAsyncResultSceneCaptureRecording>();
	UE::SceneCaptureToolset::Recording::FSceneCaptureRecorder::Get().Record(Options, DurationSeconds, Result);
	return Result;
}

TArray<FSceneCaptureRecordingStatus> USceneCaptureToolset::ListViewportRecordings()
{
	return UE::SceneCaptureToolset::Recording::FSceneCaptureRecorder::Get().List();
}
