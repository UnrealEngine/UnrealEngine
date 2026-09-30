// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "PlayerInputDebuggerMessages.h"
#include "PlayerInputDebuggerRecords.h"
#include "PlayerInputDebuggerScriptingTypes.h"

#include "PlayerInputDebuggerLibrary.generated.h"

#define UE_API PLAYERINPUTDEBUGGERSCRIPTING_API

/**
 * Python and Editor Utility Blueprint access to the Player Input Debugger.
 *
 * Drives the same FPlayerInputDebuggerModel the debugger tab shows, so a script
 * and the UI always agree on the connected instance, the event log and the
 * filters. The first call creates the model and starts instance discovery.
 *
 * Everything that talks to a connected instance is asynchronous: discovery,
 * connecting, snapshots, replay status and command results arrive over the
 * message bus on later editor ticks. Scripts should issue a request, let frames
 * pass (e.g. unreal.register_slate_post_tick_callback), then read, or bind the
 * events on UPlayerInputDebuggerSubsystem.
 *
 * The replay-file and local-replay functions are synchronous and need no
 * connection.
 */
UCLASS(MinimalAPI)
class UPlayerInputDebuggerLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	// Instances and connection

	/** Capture services discovered so far. Empty until discovery answers, a few ticks after first use. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Connection")
	static UE_API TArray<FPlayerInputDebuggerInstanceInfo> GetInstances();

	/** Sends a discovery ping now instead of waiting for the periodic one. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Connection")
	static UE_API void RefreshInstances();

	/** Adds a unicast "host:port" endpoint for devices multicast discovery cannot reach (e.g. a devkit on another subnet). */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Connection")
	static UE_API void AddStaticEndpoint(const FString& Endpoint);

	/** Returns false if the instance has not been discovered. The session reaches Connected on a later tick. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Connection")
	static UE_API bool ConnectToInstance(const FGuid& InstanceId);

	/** Connects to this editor process's own capture service. Returns false if it has not been discovered yet. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Connection")
	static UE_API bool ConnectToLocalInstance();

	/** Drops the session; the event log is kept. Auto-connect is paused until SetAutoConnectToLocalInstance(true) is called again. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Connection")
	static UE_API void Disconnect();

	/** When enabled, connects to this process as soon as it is discovered and nothing else is connected. Enabling resumes auto-connect after Disconnect(). */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Connection")
	static UE_API void SetAutoConnectToLocalInstance(bool bEnabled);

	/** Also true while an open debugger panel has auto-connect on, even after SetAutoConnectToLocalInstance(false). */
	UFUNCTION(BlueprintPure, Category = "Player Input Debugger|Connection")
	static UE_API bool IsAutoConnectToLocalInstanceEnabled();

	/** True once the capture service has acknowledged the subscription (Connected or Lost). */
	UFUNCTION(BlueprintPure, Category = "Player Input Debugger|Connection")
	static UE_API bool IsConnected();

	UFUNCTION(BlueprintPure, Category = "Player Input Debugger|Connection")
	static UE_API EPlayerInputDebuggerSessionState GetSessionState();

	/** Human-readable connection status, as shown in the debugger toolbar. */
	UFUNCTION(BlueprintPure, Category = "Player Input Debugger|Connection")
	static UE_API FString GetSessionStatusText();

	/** Returns false when there is no session. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Connection")
	static UE_API bool GetConnectedInstance(FPlayerInputDebuggerInstanceInfo& OutInstance);

	// Player controllers

	/** Player controllers of the connected instance, refreshed as they come and go. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Player Controllers")
	static UE_API TArray<FInputDebugPlayerControllerInfo> GetPlayerControllers();

	/** Snapshots and Enhanced Input state follow this player controller; INDEX_NONE lets the capture side pick. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Player Controllers")
	static UE_API void SetTargetPlayerController(int32 PlayerControllerId);

	UFUNCTION(BlueprintPure, Category = "Player Input Debugger|Player Controllers")
	static UE_API int32 GetTargetPlayerController();

	// Live state snapshots of the connected instance, refreshed a few times a second

	/**
	 * Input mode, Enhanced Input mode, mouse lock/capture, focused widget,
	 * CommonUI/CommonInput state and the input component stack of the target
	 * player controller. Returns false when there is no session.
	 */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Snapshots")
	static UE_API bool GetGlobalSnapshot(FPlayerInputDebuggerGlobalSnapshot& OutSnapshot);

	/** Highest priority first. Empty in Test builds, where the debug stack is compiled out. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Snapshots")
	static UE_API TArray<FInputDebugStackRow> GetInputComponentStack();

	/** Type of the widget with keyboard focus for the target player's Slate user; empty when nothing is focused. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Snapshots")
	static UE_API FString GetFocusedWidgetType();

	/** Applied mapping contexts, bound actions and their current values, and the active key profile. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Snapshots")
	static UE_API bool GetEnhancedInputSnapshot(FPlayerInputDebuggerEnhancedInputSnapshot& OutSnapshot);

	/** Connected input devices, their user pairing and any simulated device descriptors. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Snapshots")
	static UE_API bool GetDeviceSnapshot(FPlayerInputDebuggerDeviceSnapshot& OutSnapshot);

	/** See UE::PlayerInputDebugger::ECapability. Taken from the instance's discovery reply, so set as soon as a session exists (even while connecting). Zero with no session. */
	UFUNCTION(BlueprintPure, Category = "Player Input Debugger|Snapshots")
	static UE_API int32 GetCapabilityFlags();

	// Commands run on the connected instance. Return false when there is no session.

	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Commands")
	static UE_API bool ExecuteConsoleCommand(const FString& Command);

	/** Makes the device report a different input class / hardware identifier, e.g. to test gamepad glyph switching. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Commands")
	static UE_API bool SetSimulatedDeviceDescriptor(int32 InputDeviceId, FName InputClassName, FName HardwareDeviceIdentifierName);

	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Commands")
	static UE_API bool ClearSimulatedDeviceDescriptor(int32 InputDeviceId);

	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Commands")
	static UE_API bool SetKeyProfile(int32 PlayerControllerId, const FString& ProfileId);

	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Commands")
	static UE_API bool ResetKeyProfile(int32 PlayerControllerId);

	// Event log: input events captured on the connected instance

	/** Every record currently in the log, oldest first. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Event Log")
	static UE_API TArray<FInputDebugEventRecord> GetEventLog();

	/**
	 * Records appended after sequence number SinceSequence, for polling without
	 * re-reading the whole log. Start with 0 and pass OutNextSequence back on the
	 * next call. OutDroppedCount is how many records were trimmed by the log
	 * capacity or cleared before they could be read. Sequences never restart,
	 * so a SinceSequence past the end is treated as 0.
	 */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Event Log")
	static UE_API TArray<FInputDebugEventRecord> GetEventLogSince(int64 SinceSequence, int64& OutNextSequence, int32& OutDroppedCount);

	/** Number of records ever appended to the log; clearing does not reset it. */
	UFUNCTION(BlueprintPure, Category = "Player Input Debugger|Event Log")
	static UE_API int64 GetEventLogEndSequence();

	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Event Log")
	static UE_API void ClearEventLog();

	/** Oldest records are dropped beyond this. Shared with the debugger tab. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Event Log")
	static UE_API void SetEventLogCapacity(int32 Capacity);

	UFUNCTION(BlueprintPure, Category = "Player Input Debugger|Event Log")
	static UE_API int32 GetEventLogCapacity();

	/** Capture Slate MouseEnter/MouseLeave events, which fire constantly while the cursor crosses UI. Off by default. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Event Log")
	static UE_API void SetIncludeMouseFocusEvents(bool bInclude);

	UFUNCTION(BlueprintPure, Category = "Player Input Debugger|Event Log")
	static UE_API bool GetIncludeMouseFocusEvents();

	/** Capture zero-value legacy input events, which fire every tick per binding. Off by default. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Event Log")
	static UE_API void SetIncludeZeroValueLegacyEvents(bool bInclude);

	UFUNCTION(BlueprintPure, Category = "Player Input Debugger|Event Log")
	static UE_API bool GetIncludeZeroValueLegacyEvents();

	/** Capture Slate cursor-query results (SlateCursor records), reported whenever the answering widget or cursor type changes. Off by default. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Event Log")
	static UE_API void SetIncludeCursorEvents(bool bInclude);

	UFUNCTION(BlueprintPure, Category = "Player Input Debugger|Event Log")
	static UE_API bool GetIncludeCursorEvents();

	/** FInputDebugEventRecord::FrameNumber is a uint32, which Blueprint cannot represent (Python can read frame_number directly). */
	UFUNCTION(BlueprintPure, Category = "Player Input Debugger|Event Log")
	static UE_API int64 GetEventRecordFrameNumber(const FInputDebugEventRecord& Record);

	/** One-line summary of a record, for logs and quick inspection. */
	UFUNCTION(BlueprintPure, Category = "Player Input Debugger|Event Log")
	static UE_API FString DescribeEventRecord(const FInputDebugEventRecord& Record);

	/** Writes the given records as a JSON array. Pass GetEventLog() to save the whole log. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Event Log")
	static UE_API FPlayerInputDebuggerCommandResult SaveEventRecordsToJsonFile(const FString& FilePath, const TArray<FInputDebugEventRecord>& Records);

	/** Reads a file written by SaveEventRecordsToJsonFile. Returns false (and logs why) if the file is missing or malformed. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Event Log")
	static UE_API bool LoadEventRecordsFromJsonFile(const FString& FilePath, TArray<FInputDebugEventRecord>& OutRecords);

	// Input replay on the connected instance. Results arrive via GetReplayStatus / GetLastReplayResult.

	/** Bare file names go to the instance's Saved/InputRecordings; empty picks a timestamped name. DurationSeconds 0 records until stopped. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Replay")
	static UE_API bool StartReplayRecording(const FString& FileName, float DelaySeconds = 0.0f, float DurationSeconds = 0.0f);

	/** Records with the instance streaming events back to this machine, which writes the file; for targets with read-only disks. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Replay")
	static UE_API bool StartReplayRecordingToDesktop(const FString& FileName, float DelaySeconds = 0.0f, float DurationSeconds = 0.0f);

	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Replay")
	static UE_API bool StopReplayRecording();

	/** Plays a file from the instance's own disk. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Replay")
	static UE_API bool StartReplayPlayback(const FString& FileName, float DelaySeconds = 0.0f);

	/** Sends a file from this machine to the instance and plays it from memory. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Replay")
	static UE_API bool UploadAndPlayReplay(const FString& LocalFilePath, float DelaySeconds = 0.0f);

	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Replay")
	static UE_API bool StopReplayPlayback();

	/** bAvailable is false until the instance answers its first status poll. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Replay")
	static UE_API FPlayerInputDebuggerReplayStatus GetReplayStatus();

	/** Resolved file path or failure reason of the most recent replay command; empty until one completes. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Replay")
	static UE_API FString GetLastReplayResult();

	/**
	 * Per-event lines streamed while the instance records or plays back, newest
	 * last. Each line is "[REC] " or "[PLAY] " followed by the event's JSON; pass
	 * one to ParseInputReplayLine to inspect it.
	 */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Replay")
	static UE_API TArray<FString> GetReplayEventFeed();

	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Replay")
	static UE_API void ClearReplayEventFeed();

	// Input replay in this editor process; synchronous, no connection needed

	/** False in processes that cannot record input (commandlets, servers). */
	UFUNCTION(BlueprintPure, Category = "Player Input Debugger|Local Replay")
	static UE_API bool IsLocalInputReplayAvailable();

	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Local Replay")
	static UE_API FPlayerInputDebuggerCommandResult StartLocalInputRecording(const FString& FileName, float DelaySeconds = 0.0f, float DurationSeconds = 0.0f);

	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Local Replay")
	static UE_API FPlayerInputDebuggerCommandResult StopLocalInputRecording();

	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Local Replay")
	static UE_API FPlayerInputDebuggerCommandResult StartLocalInputPlayback(const FString& FileName, float DelaySeconds = 0.0f);

	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Local Replay")
	static UE_API FPlayerInputDebuggerCommandResult StopLocalInputPlayback();

	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Local Replay")
	static UE_API FPlayerInputDebuggerReplayStatus GetLocalInputReplayStatus();

	// Input replay files (.jsonl)

	/** Where bare recording file names resolve in this process (Saved/InputRecordings). */
	UFUNCTION(BlueprintPure, Category = "Player Input Debugger|Replay Files")
	static UE_API FString GetInputRecordingDirectory();

	/** Full paths of the .jsonl recordings in Directory, or in GetInputRecordingDirectory() when empty. Newest first. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Replay Files")
	static UE_API TArray<FString> ListInputRecordings(const FString& Directory);

	/**
	 * Reads a recording. Bare names that do not exist as given are looked up in
	 * GetInputRecordingDirectory(); paths with a separator are used as given.
	 * Returns false (and logs why) if
	 * the file cannot be read or has no valid header; malformed event lines are
	 * skipped and counted in SkippedLineCount.
	 */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Replay Files")
	static UE_API bool LoadInputReplayFile(const FString& FilePath, FPlayerInputReplayFile& OutFile);

	/**
	 * Writes a recording that StartLocalInputPlayback / UploadAndPlayReplay can play, e.g. after editing or synthesizing events.
	 * Paths resolve like the replay service's: bare names go to GetInputRecordingDirectory(), paths with a separator are used as given.
	 * Fails without writing if any event has an invalid Type or a negative or non-finite TimeSeconds, which the parser would drop.
	 */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Replay Files")
	static UE_API FPlayerInputDebuggerCommandResult SaveInputReplayFile(const FString& FilePath, const FPlayerInputReplayFile& File);

	/** Parses one event line of a recording or of the replay event feed ("[REC] "/"[PLAY] " prefixes are accepted). */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Replay Files")
	static UE_API bool ParseInputReplayLine(const FString& Line, FPlayerInputReplayEvent& OutEvent);

	/** Recomputes Description and JsonLine, e.g. after editing an event's fields. Returns false if Type or TimeSeconds is invalid. */
	UFUNCTION(BlueprintCallable, Category = "Player Input Debugger|Replay Files")
	static UE_API bool RefreshInputReplayEventText(const FPlayerInputReplayEvent& Event, FPlayerInputReplayEvent& OutEvent);
};

#undef UE_API
