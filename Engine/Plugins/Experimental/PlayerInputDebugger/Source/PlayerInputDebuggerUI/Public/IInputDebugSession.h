// Copyright Epic Games, Inc. All Rights Reserved.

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

	DECLARE_EVENT_OneParam(IInputDebugSession, FOnEventRecords, TArrayView<const FInputDebugEventRecord>);
	virtual FOnEventRecords& OnEventRecords() = 0;

	virtual FSimpleMulticastDelegate& OnStateChanged() = 0;
	virtual FSimpleMulticastDelegate& OnDevicesChanged() = 0;
	virtual FSimpleMulticastDelegate& OnEnhancedInputChanged() = 0;
	virtual FSimpleMulticastDelegate& OnGlobalInfoChanged() = 0;
	virtual FSimpleMulticastDelegate& OnPlayerControllersChanged() = 0;
};

namespace UE::PlayerInputDebugger
{
	/** Creates a session that talks to a capture service over the message bus (local or remote). */
	PLAYERINPUTDEBUGGERUI_API TSharedRef<IInputDebugSession> CreateMessageBusSession(
		const FPlayerInputDebuggerServicePong& InstanceInfo, const FMessageAddress& ServiceAddress);
}
