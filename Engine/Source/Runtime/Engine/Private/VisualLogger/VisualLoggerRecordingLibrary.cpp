// Copyright Epic Games, Inc. All Rights Reserved.

#include "VisualLogger/VisualLoggerRecordingLibrary.h"
#include "Engine/Engine.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/Paths.h"
#include "VisualLogger/VisualLogger.h"
#include "VisualLogger/VisualLoggerBinaryFileDevice.h"
#include "VisualLogger/VisualLoggerTraceDevice.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VisualLoggerRecordingLibrary)

FVisualLoggerRecordingState UVisualLoggerRecordingLibrary::GetRecordingState()
{
	FVisualLoggerRecordingState State;
#if UE_DEBUG_RECORDING_ENABLED
	const FVisualLogger& Logger = FVisualLogger::Get();
	State.bIsRecording = FVisualLogger::IsRecording();
	State.bIsRecordingToFile = Logger.IsRecordingToFile();
	State.bIsRecordingToTrace = Logger.IsRecordingToTrace();
	State.bIsRecordingOnServer = Logger.IsRecordingOnServer();
	State.bIsLoggingDisabled = GEngine && GEngine->bDisableAILogging;
	State.bUseUniqueLogNames = Logger.IsUsingUniqueNames();
#endif // UE_DEBUG_RECORDING_ENABLED
#if UE_DEBUG_RECORDING_USING_VLOG
	State.bIsRecordingSupported = true;
	const FString& LastSavedFilePath = FVisualLoggerBinaryFileDevice::Get().GetLastSavedFilePath();
	if (!LastSavedFilePath.IsEmpty())
	{
		State.LastSavedFilePath = FPaths::ConvertRelativePathToFull(LastSavedFilePath);
	}
#endif // UE_DEBUG_RECORDING_USING_VLOG
	return State;
}

void UVisualLoggerRecordingLibrary::StartRecordingToFile()
{
#if UE_DEBUG_RECORDING_USING_VLOG
	if (GEngine && GEngine->bDisableAILogging)
	{
		UKismetSystemLibrary::RaiseScriptError(
			TEXT("StartRecordingToFile: the engine's AI logging is disabled (GEngine->bDisableAILogging), so nothing would be recorded."));
		return;
	}
	if (FVisualLogger::Get().IsRecordingToFile())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("StartRecordingToFile: a file recording is already running; call StopRecordingToFile first."));
		return;
	}
	const bool bWasRecording = FVisualLogger::IsRecording();
	FVisualLogger::Get().SetIsRecordingToFile(true);
	if (!FVisualLoggerBinaryFileDevice::Get().HasOpenFile())
	{
		// discarding leaves the trace device's channel on, unlike stopping; recording goes back to what it was before this call turned it on
		FVisualLogger::Get().DiscardRecordingToFile();
		if (!bWasRecording)
		{
			FVisualLogger::Get().SetIsRecording(false);
		}
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("StartRecordingToFile: the recording file could not be created under '%s'; nothing records to file,")
			TEXT(" recording is on or off as it was, and the last saved file path is cleared.")
			, *FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir())));
		return;
	}
#else
	UKismetSystemLibrary::RaiseScriptError(
		TEXT("StartRecordingToFile: this build does not record Visual Logger entries to file (UE_DEBUG_RECORDING_USING_VLOG is off)."));
#endif // UE_DEBUG_RECORDING_USING_VLOG
}

FVisualLoggerFileRecordingResult UVisualLoggerRecordingLibrary::StopRecordingToFile()
{
	FVisualLoggerFileRecordingResult Result;
#if UE_DEBUG_RECORDING_USING_VLOG
	if (!FVisualLogger::Get().IsRecordingToFile())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("StopRecordingToFile: no file recording is running; call StartRecordingToFile first."));
		return Result;
	}
	// deliver this tick's entries to the file before it closes
	FVisualLogger::Get().Flush();
	FVisualLogger::Get().SetIsRecordingToFile(false);
	if (FVisualLogger::Get().IsRecordingToTrace())
	{
		// stopping the file devices also stopped the trace device's channel, while the recorder still reports trace recording on
		FVisualLoggerTraceDevice::Get().StartRecordingToFile(/*TimeStamp*/ 0.0);
	}
	const FString& LastSavedFilePath = FVisualLoggerBinaryFileDevice::Get().GetLastSavedFilePath();
	Result.bFileWritten = !LastSavedFilePath.IsEmpty();
	if (Result.bFileWritten)
	{
		Result.FilePath = FPaths::ConvertRelativePathToFull(LastSavedFilePath);
	}
#else
	UKismetSystemLibrary::RaiseScriptError(
		TEXT("StopRecordingToFile: this build does not record Visual Logger entries to file (UE_DEBUG_RECORDING_USING_VLOG is off)."));
#endif // UE_DEBUG_RECORDING_USING_VLOG
	return Result;
}

void UVisualLoggerRecordingLibrary::SetRecordingToTrace(const bool bEnabled)
{
#if UE_DEBUG_RECORDING_ENABLED
	FVisualLogger::Get().SetIsRecordingToTrace(bEnabled);
#else
	UKismetSystemLibrary::RaiseScriptError(
		TEXT("SetRecordingToTrace: this build does not record Visual Logger entries (UE_DEBUG_RECORDING_ENABLED is off)."));
#endif // UE_DEBUG_RECORDING_ENABLED
}

void UVisualLoggerRecordingLibrary::FlushRecording()
{
#if UE_DEBUG_RECORDING_USING_VLOG
	if (!FVisualLogger::IsRecording())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("FlushRecording: not recording; there is nothing to flush. Call EnableRecording(true) first."));
		return;
	}
	FVisualLogger::Get().Flush();
#else
	UKismetSystemLibrary::RaiseScriptError(
		TEXT("FlushRecording: this build does not record Visual Logger entries (UE_DEBUG_RECORDING_USING_VLOG is off)."));
#endif // UE_DEBUG_RECORDING_USING_VLOG
}
