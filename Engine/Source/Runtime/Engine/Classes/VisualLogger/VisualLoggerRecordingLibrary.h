// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "VisualLogger/VisualLoggerScriptingTypes.h"
#include "VisualLoggerRecordingLibrary.generated.h"

/**
 * Script control of the Visual Logger recording: its state, recording to file and to trace, and the flush.
 * Turning the recording itself on and off is VisualLoggerLibrary.EnableRecording.
 */
UCLASS(MinimalAPI, meta = (ScriptName = "VisualLoggerRecordingLibrary"))
class UVisualLoggerRecordingLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * The recording state and modes.
	 * The fields are false where their recording path is compiled out (see bIsRecordingSupported).
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable))
	static FVisualLoggerRecordingState GetRecordingState();

	/**
	 * Starts writing entries to a .bvlog file under the project's Logs directory, turning recording on if needed.
	 * EnableRecording(true or false) while a file recording runs finalizes the file.
	 * A world teardown closes the file and starts a new one, so one session can produce several files.
	 * StopRecordingToFile reports only the last.
	 * That EnableRecording call stops every file device through the engine's path, the trace device's channel included.
	 * The trace recording flag stays on regardless.
	 * StopRecordingToFile restores that channel, and EnableRecording does not.
	 * Raises when this build does not record, when the engine's AI logging is disabled, or when a file recording is already running.
	 * Also raises when the file cannot be created under the project's Logs directory.
	 * A start that fails on the file leaves recording on or off as it was before the call and clears the last saved file path.
	 * The other raises change nothing.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable))
	static void StartRecordingToFile();

	/**
	 * Flushes the entries written this tick, closes the file and returns where it went.
	 * That is its final name, or its temporary name under Logs when the rename failed.
	 * Recording itself stays on, and so does trace recording when it was on.
	 * Raises when no file recording is running.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable))
	static FVisualLoggerFileRecordingResult StopRecordingToFile();

	/**
	 * Sends entries to the Insights trace (what the Rewind Debugger reads).
	 * Enabling turns recording on if needed.
	 * Raises when this build does not record.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable))
	static void SetRecordingToTrace(bool bEnabled);

	/**
	 * Delivers the entries written this tick to the recording devices and readers now instead of at the end of the tick.
	 * Entries an owner writes later in the same tick land in a second entry with the same time stamp.
	 * Raises when not recording.
	 */
	UFUNCTION(Category = "Debug|VisualLogger", meta = (PythonCallable))
	static ENGINE_API void FlushRecording();
};
