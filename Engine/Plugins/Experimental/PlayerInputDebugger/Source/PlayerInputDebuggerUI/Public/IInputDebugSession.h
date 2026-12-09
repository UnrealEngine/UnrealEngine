// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "CoreMinimal.h"
#include "PlayerInputDebuggerMessages.h"

struct FMessageAddress;

enum class EInputDebugSessionState : uint8
{
	Disconnected,
	/** Subscribe request sent, waiting for the service to acknowledge. */
	Connecting,
	Connected,
	/** No traffic from the service for a while (frozen, hitching, or gone); auto-recovers on the next message. */
	Lost,
};

/**
 * A live debugging session against one captured instance (editor, PIE host, or
 * cooked client). The debugger widgets only consume this interface, so they
 * work identically whether the data comes from the local process or a remote
 * device. Implemented by FMessageBusInputDebugSession.
 *
 * All methods and events are game-thread only.
 */
class IInputDebugSession
{
public:
	virtual ~IInputDebugSession() = default;

	virtual void Connect() = 0;
	virtual void Disconnect() = 0;

	virtual EInputDebugSessionState GetState() const = 0;
	virtual FText GetStatusText() const = 0;

	/** Discovery pong describing the attached instance (name, platform, build config, ...). */
	virtual const FPlayerInputDebuggerServicePong& GetInstanceInfo() const = 0;

	/** See UE::PlayerInputDebugger::ECapability; valid once connected. */
	virtual uint32 GetCapabilityFlags() const = 0;

	virtual const TArray<FInputDebugPlayerControllerInfo>& GetPlayerControllers() const = 0;
	virtual void SetTargetPlayerController(int32 PlayerControllerId) = 0;
	virtual int32 GetTargetPlayerController() const = 0;

	virtual const FPlayerInputDebuggerDeviceSnapshot& GetDevices() const = 0;
	virtual const FPlayerInputDebuggerEnhancedInputSnapshot& GetEnhancedInput() const = 0;
	virtual const FPlayerInputDebuggerGlobalSnapshot& GetGlobalInfo() const = 0;

	/** Capture-side event filtering; see UE::PlayerInputDebugger::EEventFilter. */
	virtual void SetEventFilterFlags(uint32 EventFilterFlags) = 0;
	virtual uint32 GetEventFilterFlags() const = 0;

	virtual void SetSimulatedDeviceDescriptor(int32 InputDeviceId, FName InputClassName, FName HardwareDeviceIdentifierName, bool bClear) = 0;
	virtual void SetKeyProfile(int32 PlayerControllerId, const FString& ProfileId, bool bResetToDefault) = 0;

	/** Runs a console command on the captured instance. No-op unless connected. */
	virtual void ExecuteConsoleCommand(const FString& Command) = 0;

	/** Responses kept per session; older ones are forgotten. */
	static constexpr int32 MaxRetainedEnhancedInputCommandResponses = 64;

	/**
	 * Calls an Enhanced Input subsystem function on the instance (see
	 * FPlayerInputDebuggerEnhancedInputCommandRequest). Assigns and returns the
	 * command id, or an invalid id with nothing sent when the instance does not
	 * advertise ECapability::EnhancedInputCommands or the session has no
	 * endpoint. The response arrives on a later tick: poll
	 * TryGetEnhancedInputCommandResponse or bind OnEnhancedInputCommandResponse.
	 */
	virtual FGuid SendEnhancedInputCommand(FPlayerInputDebuggerEnhancedInputCommandRequest Request) = 0;

	/** True while a command sent from this session has not been answered. Pending ids are dropped on Disconnect, since the instance will not answer them. */
	virtual bool IsEnhancedInputCommandPending(const FGuid& CommandId) const = 0;

	/** The response to a command sent from this session, if it has arrived and is among the newest MaxRetainedEnhancedInputCommandResponses. */
	virtual bool TryGetEnhancedInputCommandResponse(const FGuid& CommandId, FPlayerInputDebuggerEnhancedInputCommandResponse& OutResponse) const = 0;

	/**
	 * Input replay control. Commands run on the attached instance's replay
	 * endpoint; file names are resolved on that instance's disk (bare names go
	 * to its Saved/InputRecordings). Results arrive via GetReplayStatus /
	 * GetLastReplayResultText. No-ops unless connected.
	 */
	virtual void StartReplayRecording(const FString& OptionalFileName, float DelaySeconds = 0.0f, float DurationSeconds = 0.0f) = 0;

	/**
	 * Records with the target streaming events back to THIS machine, which
	 * writes the .jsonl locally (the Unreal-Insights model). Use for targets
	 * whose disk is not writable (console devkits). The written path is reported
	 * via GetLastReplayResultText when the stream ends.
	 */
	virtual void StartReplayRecordingToDesktop(const FString& SuggestedFileName, float DelaySeconds = 0.0f, float DurationSeconds = 0.0f) = 0;

	virtual void StopReplayRecording() = 0;
	virtual void StartReplayPlayback(const FString& FileName, float DelaySeconds = 0.0f) = 0;
	virtual void StopReplayPlayback() = 0;

	/**
	 * Reads a recording file on THIS machine and streams it to the connected
	 * instance, which plays it directly from memory - never written to the
	 * target's disk - so a local file can be replayed on a remote target (e.g. a
	 * console devkit whose disk is read-only) without copying it there first.
	 */
	virtual void UploadAndPlayReplay(const FString& LocalFilePath, float DelaySeconds = 0.0f) = 0;

	/** Latest replay status polled from the instance; default-constructed (bAvailable false) until the first response arrives. */
	virtual const FPlayerInputDebuggerReplayStatusResponse& GetReplayStatus() const = 0;

	/**
	 * Live per-event feed lines ("[REC] ..." / "[PLAY] ...") streamed while the
	 * instance records or plays back, newest last, ring-buffered. Compare
	 * GetReplayEventFeedVersion to detect changes cheaply from UI polling.
	 */
	virtual const TArray<TSharedPtr<FString>>& GetReplayEventFeed() const = 0;
	virtual uint32 GetReplayEventFeedVersion() const = 0;

	/** Clears the local feed ring buffer (a view-side reset; the target keeps streaming). */
	virtual void ClearReplayEventFeed() = 0;

	/** Human-readable result of the most recent replay command (resolved file path or failure reason); empty until one completes. */
	virtual FText GetLastReplayResultText() const = 0;

	DECLARE_EVENT_OneParam(IInputDebugSession, FOnEventRecords, TArrayView<const FInputDebugEventRecord>);
	virtual FOnEventRecords& OnEventRecords() = 0;

	DECLARE_EVENT_OneParam(IInputDebugSession, FOnEnhancedInputCommandResponse, const FPlayerInputDebuggerEnhancedInputCommandResponse&);
	virtual FOnEnhancedInputCommandResponse& OnEnhancedInputCommandResponse() = 0;

	virtual FSimpleMulticastDelegate& OnStateChanged() = 0;
	virtual FSimpleMulticastDelegate& OnDevicesChanged() = 0;
	virtual FSimpleMulticastDelegate& OnEnhancedInputChanged() = 0;
	virtual FSimpleMulticastDelegate& OnGlobalInfoChanged() = 0;
	virtual FSimpleMulticastDelegate& OnPlayerControllersChanged() = 0;
	virtual FSimpleMulticastDelegate& OnReplayStatusChanged() = 0;
};

namespace UE::PlayerInputDebugger
{
	/** Creates a session that talks to a capture service over the message bus (local or remote). */
	PLAYERINPUTDEBUGGERUI_API TSharedRef<IInputDebugSession> CreateMessageBusSession(
		const FPlayerInputDebuggerServicePong& InstanceInfo, const FMessageAddress& ServiceAddress);
}
