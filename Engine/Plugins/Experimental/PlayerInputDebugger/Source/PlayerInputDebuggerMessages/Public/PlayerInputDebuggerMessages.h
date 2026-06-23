// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/Guid.h"
#include "PlayerInputDebuggerRecords.h"
#include "UObject/ObjectMacros.h"
#include "PlayerInputDebuggerMessages.generated.h"

/**
 * Message bus protocol between the PlayerInputDebugger capture service running
 * inside a game/editor instance and a debugger UI (editor tab or the standalone
 * PlayerInputDebugger program).
 *
 * Flow:
 *   1. Tool publishes FPlayerInputDebuggerServicePing; every reachable capture
 *      service replies with a unicast FPlayerInputDebuggerServicePong.
 *   2. Tool sends FPlayerInputDebuggerSubscribeRequest to the chosen service and
 *      receives FPlayerInputDebuggerSubscribeAck.
 *   3. Service streams event batches and snapshots (unicast per subscriber) while
 *      the tool sends FPlayerInputDebuggerHeartbeat every few seconds. Subscribers
 *      that stop heartbeating are dropped.
 *
 * Versioning: the handshake messages carry a protocol version; mismatched tools
 * are rejected at subscribe time. Evolve the protocol by adding fields only —
 * message bus struct serialization tolerates unknown and missing fields.
 */

namespace UE::PlayerInputDebugger
{
	inline constexpr uint16 ProtocolVersion = 1;

	/** Data topics a subscriber can opt into (FPlayerInputDebuggerSubscribeRequest::TopicMask). */
	namespace ETopic
	{
		inline constexpr uint32 Events            = 1 << 0;
		inline constexpr uint32 Devices           = 1 << 1;
		inline constexpr uint32 EnhancedInput     = 1 << 2;
		inline constexpr uint32 GlobalInfo        = 1 << 3;
		inline constexpr uint32 PlayerControllers = 1 << 4;
		inline constexpr uint32 All               = Events | Devices | EnhancedInput | GlobalInfo | PlayerControllers;
	}

	/** Capture-side event filters (FPlayerInputDebuggerSubscribeRequest::EventFilterFlags). */
	namespace EEventFilter
	{
		/** Include Slate MouseEnter/MouseLeave events (high rate while the cursor moves across UI). */
		inline constexpr uint32 IncludeMouseFocusEvents = 1 << 0;
		/** Include legacy (non-Enhanced-Input) events whose value is zero; these fire every tick per binding. */
		inline constexpr uint32 IncludeZeroValueLegacyEvents = 1 << 1;
	}

	/** What the captured instance can provide (FPlayerInputDebuggerServicePong::CapabilityFlags). */
	namespace ECapability
	{
		/** Slate input/mouse-capture/preprocessor events; requires WITH_SLATE_DEBUGGING (off in Test + Shipping). */
		inline constexpr uint32 SlateEvents = 1 << 0;
		/** Player input events; requires UE_PLAYER_INPUT_INCLUDE_DEBUG (off in Shipping). */
		inline constexpr uint32 PlayerInputEvents = 1 << 1;
		/** CommonUI/CommonInput state in the global snapshot. */
		inline constexpr uint32 CommonUI = 1 << 2;
		/** Input component stack; requires APlayerController debug stack (off in Test + Shipping). */
		inline constexpr uint32 InputComponentStack = 1 << 3;
	}
}

/* Discovery
 *****************************************************************************/

/** Published by tools to discover capture services on the network (and in-process). */
USTRUCT()
struct FPlayerInputDebuggerServicePing
{
	GENERATED_BODY()

	UPROPERTY()
	uint16 ProtocolVersion = 0;
};

/** Unicast reply from a capture service describing its instance. */
USTRUCT()
struct FPlayerInputDebuggerServicePong
{
	GENERATED_BODY()

	UPROPERTY()
	uint16 ProtocolVersion = 0;

	/** FApp::GetInstanceId of the captured instance. */
	UPROPERTY()
	FGuid InstanceId;

	UPROPERTY()
	FGuid SessionId;

	UPROPERTY()
	FString InstanceName;

	UPROPERTY()
	FString SessionName;

	UPROPERTY()
	FString ProjectName;

	/** Computer or device name the instance is running on. */
	UPROPERTY()
	FString DeviceName;

	UPROPERTY()
	FString PlatformName;

	UPROPERTY()
	FString BuildConfiguration;

	UPROPERTY()
	bool bIsEditor = false;

	UPROPERTY()
	int32 EngineVersion = 0;

	UPROPERTY()
	int32 NumPlayerControllers = 0;

	/** See UE::PlayerInputDebugger::ECapability. */
	UPROPERTY()
	uint32 CapabilityFlags = 0;
};

/* Session management
 *****************************************************************************/

/** Sent by a tool to start receiving data from a capture service. */
USTRUCT()
struct FPlayerInputDebuggerSubscribeRequest
{
	GENERATED_BODY()

	UPROPERTY()
	uint16 ProtocolVersion = 0;

	/** See UE::PlayerInputDebugger::ETopic. */
	UPROPERTY()
	uint32 TopicMask = 0;

	/** See UE::PlayerInputDebugger::EEventFilter. */
	UPROPERTY()
	uint32 EventFilterFlags = 0;

	/** Upper bound on Enhanced Input / global snapshot sends, per second. */
	UPROPERTY()
	float SnapshotRateHz = 5.f;

	/** Player controller to target for snapshots; INDEX_NONE selects the first local PC. */
	UPROPERTY()
	int32 TargetPlayerControllerId = INDEX_NONE;
};

/** Reply to FPlayerInputDebuggerSubscribeRequest. */
USTRUCT()
struct FPlayerInputDebuggerSubscribeAck
{
	GENERATED_BODY()

	UPROPERTY()
	bool bAccepted = false;

	/** Populated when bAccepted is false (e.g. protocol version mismatch). */
	UPROPERTY()
	FString Error;

	/** See UE::PlayerInputDebugger::ECapability. */
	UPROPERTY()
	uint32 CapabilityFlags = 0;

	/** Initial player controller list so the UI can populate immediately. */
	UPROPERTY()
	TArray<FInputDebugPlayerControllerInfo> PlayerControllers;
};

/** Changes topics/filters/target of an existing subscription. */
USTRUCT()
struct FPlayerInputDebuggerSubscriptionUpdate
{
	GENERATED_BODY()

	UPROPERTY()
	uint32 TopicMask = 0;

	UPROPERTY()
	uint32 EventFilterFlags = 0;

	UPROPERTY()
	float SnapshotRateHz = 5.f;

	UPROPERTY()
	int32 TargetPlayerControllerId = INDEX_NONE;
};

/** Ends a subscription. */
USTRUCT()
struct FPlayerInputDebuggerUnsubscribe
{
	GENERATED_BODY()
};

/**
 * Keepalive sent periodically by subscribed tools. The service drops
 * subscribers it has not heard from within its timeout window.
 */
USTRUCT()
struct FPlayerInputDebuggerHeartbeat
{
	GENERATED_BODY()
};

/* Data streams (service -> subscriber, unicast)
 *****************************************************************************/

/** Input event records captured since the last batch; flushed at most once per frame. */
USTRUCT()
struct FPlayerInputDebuggerEventBatch
{
	GENERATED_BODY()

	/** Monotonic per-subscriber serial so the tool can detect lost batches. */
	UPROPERTY()
	uint64 BatchSerial = 0;

	/** Events dropped on the capture side since the last batch due to the per-batch cap. */
	UPROPERTY()
	uint32 DroppedEventCount = 0;

	UPROPERTY()
	TArray<FInputDebugEventRecord> Events;
};

/** Full device list; sent on subscribe and whenever a device delegate fires. */
USTRUCT()
struct FPlayerInputDebuggerDeviceSnapshot
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FInputDebugDeviceRecord> Devices;

	/** EInputDeviceMappingPolicy of the captured platform, already resolved to text. */
	UPROPERTY()
	FString DeviceMappingPolicyText;

	/** Options for the simulated-descriptor picker (UInputPlatformSettings hardware devices). */
	UPROPERTY()
	TArray<FInputDebugHardwareDeviceOption> AvailableHardwareDevices;
};

/** Enhanced Input state of the targeted player controller; rate-capped, suppressed when unchanged. */
USTRUCT()
struct FPlayerInputDebuggerEnhancedInputSnapshot
{
	GENERATED_BODY()

	UPROPERTY()
	int32 PlayerControllerId = INDEX_NONE;

	/** False when the target PC has no local player or Enhanced Input subsystem. */
	UPROPERTY()
	bool bSubsystemAvailable = false;

	/** Contexts sorted by priority, highest first. */
	UPROPERTY()
	TArray<FInputDebugMappingContextRow> Contexts;

	/** Action rows reference their context via FInputDebugActionRow::OwningContextIndex. */
	UPROPERTY()
	TArray<FInputDebugActionRow> Actions;

	UPROPERTY()
	FInputDebugKeyProfileInfo KeyProfile;
};

/** Global input state of the targeted player controller; rate-capped, suppressed when unchanged. */
USTRUCT()
struct FPlayerInputDebuggerGlobalSnapshot
{
	GENERATED_BODY()

	UPROPERTY()
	int32 PlayerControllerId = INDEX_NONE;

	UPROPERTY()
	FString FocusedWidgetType;

	/** APlayerController::GetCurrentInputModeDebugString. */
	UPROPERTY()
	FString InputModeText;

	/** Enhanced Input subsystem input mode tag container. */
	UPROPERTY()
	FString EnhancedInputModeText;

	UPROPERTY()
	FString MouseLockModeText;

	UPROPERTY()
	FString MouseCaptureModeText;

	UPROPERTY()
	bool bMousePositionValid = false;

	UPROPERTY()
	FVector2D MousePosition = FVector2D::ZeroVector;

	/** CommonUI fields; empty when the instance lacks CommonUI (see ECapability::CommonUI). */
	UPROPERTY()
	FString CommonInputTypeText;

	UPROPERTY()
	FString GamepadName;

	UPROPERTY()
	FString CommonUIInputModeText;

	UPROPERTY()
	FString ActiveInputConfigText;

	/** Only populated when ECapability::InputComponentStack is available. */
	UPROPERTY()
	TArray<FInputDebugStackRow> InputComponentStack;
};

/** Player controller list; sent on change and revalidated periodically. */
USTRUCT()
struct FPlayerInputDebuggerPlayerControllerList
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FInputDebugPlayerControllerInfo> PlayerControllers;
};

/* Commands (tool -> service, acked)
 *****************************************************************************/

/** Sets or clears a simulated hardware device descriptor on the captured instance. */
USTRUCT()
struct FPlayerInputDebuggerSetSimulatedDeviceRequest
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid CommandId;

	/** FInputDeviceId internal id of the device to override. */
	UPROPERTY()
	int32 InputDeviceId = INDEX_NONE;

	UPROPERTY()
	FName InputClassName;

	UPROPERTY()
	FName HardwareDeviceIdentifierName;

	/** True to clear the active override instead of setting one. */
	UPROPERTY()
	bool bClear = false;
};

/** Sets or resets the mappable key profile for the targeted player. */
USTRUCT()
struct FPlayerInputDebuggerSetKeyProfileRequest
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid CommandId;

	UPROPERTY()
	int32 PlayerControllerId = INDEX_NONE;

	UPROPERTY()
	FString ProfileId;

	/** True to reset to the default profile; ProfileId is ignored. */
	UPROPERTY()
	bool bResetToDefault = false;
};

/**
 * Runs a console command on the captured instance. The service queues it on
 * GEngine->DeferredCommands so it executes in the normal console context next
 * tick. Accepted only from the active subscriber.
 */
USTRUCT()
struct FPlayerInputDebuggerConsoleCommandRequest
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid CommandId;

	UPROPERTY()
	FString Command;
};

/** Result of a command request. */
USTRUCT()
struct FPlayerInputDebuggerCommandAck
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid CommandId;

	UPROPERTY()
	bool bSuccess = false;

	UPROPERTY()
	FString Error;
};
