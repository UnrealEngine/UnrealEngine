// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
 * message bus struct serialization tolerates unknown and missing fields — and
 * advertise new data with an ECapability flag instead of bumping the version.
 * Unknown enum values are NOT tolerated: the receiver silently keeps the field's
 * default. So a new enum value may only be sent to tools that declare they
 * understand it (FPlayerInputDebuggerSubscribeRequest::ToolFeatureFlags).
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
		/** Include Slate cursor-query results (SlateCursor records); Slate reports one whenever the answering widget or cursor type changes, so they are frequent while the mouse moves over varied UI. */
		inline constexpr uint32 IncludeCursorEvents = 1 << 2;
	}

	/** What the subscribing tool understands (FPlayerInputDebuggerSubscribeRequest::ToolFeatureFlags). */
	namespace EToolFeature
	{
		/** The SlateFocus/SlateNavigation/SlateCursor sources. Without it the capture service withholds them, since an older tool would read them as EInputDebugEventSource::Slate. */
		inline constexpr uint32 SlateRoutingSources = 1 << 0;
		/** Everything this build of the tool understands. */
		inline constexpr uint32 All = SlateRoutingSources;
	}

	/**
	 * FTagMetaData tag a debugger UI adds to its root widgets. The capture side
	 * marks records whose target or handler widget sits under a tagged widget
	 * (FInputDebugEventRecord::bRoutedToDebuggerUI) so a UI hosted inside the
	 * captured process can hide the input it generates itself.
	 */
	inline constexpr const TCHAR* DebuggerUIWidgetTag = TEXT("PlayerInputDebuggerUI");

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
		/**
		 * Slate focus/navigation/cursor sources, unhandled Slate events, and the Slate
		 * record fields that go with them (bRoutedToDebuggerUI, SourceWidgetType,
		 * SlateUserIndex, device names). Requires WITH_SLATE_DEBUGGING.
		 */
		inline constexpr uint32 SlateRoutingEvents = 1 << 4;
		/** Answers FPlayerInputDebuggerEnhancedInputCommandRequest. Older instances have no handler for it, so a tool must not wait on one without this flag. */
		inline constexpr uint32 EnhancedInputCommands = 1 << 5;
	}

	/** EMappingQueryIssue (EnhancedInput) flags; DefaultMappingIssues::StandardFatal, the usual blocking set, is all of them. */
	namespace EMappingQueryIssueFlags
	{
		inline constexpr int32 ReservedByAction                  = 1 << 0;
		inline constexpr int32 HidesExistingMapping              = 1 << 1;
		inline constexpr int32 HiddenByExistingMapping           = 1 << 2;
		inline constexpr int32 CollisionWithMappingInSameContext = 1 << 3;
		inline constexpr int32 ForcesTypePromotion               = 1 << 4;
		inline constexpr int32 ForcesTypeDemotion                = 1 << 5;
		inline constexpr int32 StandardFatal = ReservedByAction | HidesExistingMapping | HiddenByExistingMapping | CollisionWithMappingInSameContext | ForcesTypePromotion | ForcesTypeDemotion;
	}

	/** Wire values of FPlayerInputDebuggerReplayStatusResponse::State (mirrors FInputReplayStatus::EState). */
	namespace EReplayState
	{
		inline constexpr int32 Idle            = 0;
		inline constexpr int32 Recording       = 1;
		inline constexpr int32 Playing         = 2;
		/** A delayed start is counting down (see the response's PendingDelay* fields). */
		inline constexpr int32 PendingRecord   = 3;
		inline constexpr int32 PendingPlayback = 4;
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

	/** Runtime target type: "Editor", "Server", "Client", or "Game". */
	UPROPERTY()
	FString TargetType;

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

	/** See UE::PlayerInputDebugger::EToolFeature. Zero from tools that predate it. */
	UPROPERTY()
	uint32 ToolFeatureFlags = 0;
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
USTRUCT(BlueprintType)
struct FPlayerInputDebuggerDeviceSnapshot
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TArray<FInputDebugDeviceRecord> Devices;

	/** EInputDeviceMappingPolicy of the captured platform, already resolved to text. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString DeviceMappingPolicyText;

	/** Options for the simulated-descriptor picker (UInputPlatformSettings hardware devices). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TArray<FInputDebugHardwareDeviceOption> AvailableHardwareDevices;
};

/** Enhanced Input state of the targeted player controller; rate-capped, suppressed when unchanged. */
USTRUCT(BlueprintType)
struct FPlayerInputDebuggerEnhancedInputSnapshot
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 PlayerControllerId = INDEX_NONE;

	/** False when the target PC has no local player or Enhanced Input subsystem. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bSubsystemAvailable = false;

	/** Contexts sorted by priority, highest first. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TArray<FInputDebugMappingContextRow> Contexts;

	/** Action rows reference their context via FInputDebugActionRow::OwningContextIndex. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TArray<FInputDebugActionRow> Actions;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FInputDebugKeyProfileInfo KeyProfile;
};

/** Global input state of the targeted player controller; rate-capped, suppressed when unchanged. */
USTRUCT(BlueprintType)
struct FPlayerInputDebuggerGlobalSnapshot
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 PlayerControllerId = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString FocusedWidgetType;

	/** APlayerController::GetCurrentInputModeDebugString. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString InputModeText;

	/** Enhanced Input subsystem input mode tag container. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString EnhancedInputModeText;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString MouseLockModeText;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString MouseCaptureModeText;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bMousePositionValid = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FVector2D MousePosition = FVector2D::ZeroVector;

	/** CommonUI fields; empty when the instance lacks CommonUI (see ECapability::CommonUI). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString CommonInputTypeText;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString GamepadName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString CommonUIInputModeText;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString ActiveInputConfigText;

	/** Only populated when ECapability::InputComponentStack is available. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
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

/** Which IEnhancedInputSubsystemInterface function an FPlayerInputDebuggerEnhancedInputCommandRequest calls. Values are named after those functions. */
UENUM(BlueprintType)
enum class EInputDebugEnhancedInputOperation : uint8
{
	/** Rejected by the instance. Also what an instance older than the tool reads for an operation it does not know. */
	None,
	AddMappingContext,
	RemoveMappingContext,
	ClearAllMappings,
	RequestRebuildControlMappings,
	HasMappingContext,
	GetInputMode,
	SetInputMode,
	AppendTagsToInputMode,
	RemoveTagsFromInputMode,
	InjectInputForAction,
	InjectInputForPlayerMapping,
	StartContinuousInputInjectionForAction,
	StartContinuousInputInjectionForPlayerMapping,
	UpdateValueOfContinuousInputInjectionForAction,
	UpdateValueOfContinuousInputInjectionForPlayerMapping,
	StopContinuousInputInjectionForAction,
	StopContinuousInputInjectionForPlayerMapping,
	QueryKeysMappedToAction,
	QueryMapKeyInActiveContextSet,
};

/** Mirror of EInputMappingRebuildType (EnhancedInput). */
UENUM(BlueprintType)
enum class EInputDebugMappingRebuildType : uint8
{
	None,
	Rebuild,
	RebuildWithFlush,
};

/**
 * Calls one function of the Enhanced Input subsystem of a player controller's
 * local player on the captured instance. Only the fields the operation uses
 * are read; the rest keep their defaults. Answered with
 * FPlayerInputDebuggerEnhancedInputCommandResponse. Accepted only from the
 * active subscriber, like console commands.
 *
 * The option fields mirror FModifyContextOptions (EnhancedInput) with the
 * same defaults.
 */
USTRUCT(BlueprintType)
struct FPlayerInputDebuggerEnhancedInputCommandRequest
{
	GENERATED_BODY()

	/** Assigned by the session when the request is sent. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FGuid CommandId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	EInputDebugEnhancedInputOperation Operation = EInputDebugEnhancedInputOperation::None;

	/** INDEX_NONE targets the subscriber's target player controller (the first local one when that is also unset). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	int32 PlayerControllerId = INDEX_NONE;

	/** Asset path of a UInputMappingContext, or the name of one that is already loaded on the instance. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	FString MappingContext;

	/** Asset path of a UInputAction, or the name of one that is already loaded on the instance. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	FString InputAction;

	/** Mapping name of a player mappable key setting, for the *ForPlayerMapping operations. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	FName MappingName;

	/** AddMappingContext priority. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	int32 Priority = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	bool bIgnoreAllPressedKeysUntilRelease = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	bool bForceImmediately = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	bool bNotifyUserSettings = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	EInputDebugMappingRebuildType RebuildType = EInputDebugMappingRebuildType::Rebuild;

	/** Gameplay tag names for the input mode operations; every tag must exist on the instance. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	TArray<FString> Tags;

	/** Value to inject, converted to the action's value type (X for Boolean and Axis1D, X and Y for Axis2D). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	FVector Value = FVector::ZeroVector;

	/** UInputModifier classes (names or class paths) instantiated on the instance and applied to the injected input. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	TArray<FString> ModifierClasses;

	/** UInputTrigger classes (names or class paths) instantiated on the instance and applied to the injected input. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	TArray<FString> TriggerClasses;

	/** Key to test with QueryMapKeyInActiveContextSet. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	FKey Key;

	/** See UE::PlayerInputDebugger::EMappingQueryIssueFlags; issues in this set make QueryMapKeyInActiveContextSet answer NotMappable. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	int32 BlockingIssueFlags = UE::PlayerInputDebugger::EMappingQueryIssueFlags::StandardFatal;
};

/** Outcome of an FPlayerInputDebuggerEnhancedInputCommandRequest. The query fields are filled by the operations named in their comments and left empty otherwise. */
USTRUCT(BlueprintType)
struct FPlayerInputDebuggerEnhancedInputCommandResponse
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FGuid CommandId;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	EInputDebugEnhancedInputOperation Operation = EInputDebugEnhancedInputOperation::None;

	/** The player controller the command ran against, after resolving INDEX_NONE. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 PlayerControllerId = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bSuccess = false;

	/** Why the command was rejected; empty on success. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString Error;

	/** HasMappingContext, AddMappingContext and RemoveMappingContext: whether the context is applied after the call. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bHasMappingContext = false;

	/** Priority of the applied context when bHasMappingContext is true. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 Priority = 0;

	/** GetInputMode and the input mode operations: the mode's tags after the call. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TArray<FString> InputModeTags;

	/** QueryKeysMappedToAction. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TArray<FKey> Keys;

	/** QueryMapKeyInActiveContextSet: EMappingQueryResult value name, e.g. MappingAvailable. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString MappingQueryResult;

	/** QueryMapKeyInActiveContextSet: one "Issue: Context / Action" line per FMappingQueryIssue. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	TArray<FString> MappingQueryIssues;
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

/* Input replay control (tool -> replay endpoint)
 *
 * These messages target the replay endpoint hosted by the PlayerInputDebuggerReplay
 * module, a separate endpoint from the capture service. Tools only learn the
 * capture service's address from discovery, so replay requests are published
 * bus-wide carrying the target's InstanceId (FApp::GetInstanceId, the same
 * identity FPlayerInputDebuggerServicePong reports); the replay endpoint ignores
 * requests addressed to other instances. Replies are unicast to the sender.
 *****************************************************************************/

/** Starts recording all platform input events on the targeted instance. */
USTRUCT()
struct FPlayerInputDebuggerReplayStartRecordingRequest
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid InstanceId;

	UPROPERTY()
	FGuid CommandId;

	/**
	 * Output file name. With bStreamToRequester it is only a suggested base name
	 * for the file the requesting tool writes; otherwise it resolves on the
	 * targeted instance's disk (bare names go to its InputRecordings dir). Empty
	 * generates a timestamped name.
	 */
	UPROPERTY()
	FString OptionalFileName;

	/** Seconds to wait before recording actually starts (0 = immediate); a countdown shows on the target. */
	UPROPERTY()
	float DelaySeconds = 0.0f;

	/** When greater than zero, the recording stops automatically after this many seconds. */
	UPROPERTY()
	float DurationSeconds = 0.0f;

	/**
	 * When true, the target does NOT write a file; it streams recorded events
	 * back to this requester (StreamBegin/Batch/End) which writes the file on
	 * its own disk. This is the Unreal-Insights model - required for targets
	 * whose disk is not writable at runtime (e.g. console devkits).
	 */
	UPROPERTY()
	bool bStreamToRequester = false;
};

/** Stops the active input recording on the targeted instance and finalizes the file. */
USTRUCT()
struct FPlayerInputDebuggerReplayStopRecordingRequest
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid InstanceId;

	UPROPERTY()
	FGuid CommandId;
};

/** Plays back a recorded input file on the targeted instance. */
USTRUCT()
struct FPlayerInputDebuggerReplayStartPlaybackRequest
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid InstanceId;

	UPROPERTY()
	FGuid CommandId;

	/** File to play, resolved on the targeted instance's disk (bare names resolve against its Saved/InputRecordings). */
	UPROPERTY()
	FString FileName;

	/** Seconds to wait before playback actually starts (0 = immediate); a countdown shows on the target. */
	UPROPERTY()
	float DelaySeconds = 0.0f;
};

/** Stops the active input playback on the targeted instance, releasing any held keys/buttons. */
USTRUCT()
struct FPlayerInputDebuggerReplayStopPlaybackRequest
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid InstanceId;

	UPROPERTY()
	FGuid CommandId;
};

/** Asks the targeted instance for its current replay state; answered with FPlayerInputDebuggerReplayStatusResponse. */
USTRUCT()
struct FPlayerInputDebuggerReplayStatusRequest
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid InstanceId;
};

/**
 * Replay state of an instance (mirrors FInputReplayStatus). Sent in reply to
 * FPlayerInputDebuggerReplayStatusRequest and after every replay command so the
 * tool refreshes without waiting for its next poll.
 */
USTRUCT()
struct FPlayerInputDebuggerReplayStatusResponse
{
	GENERATED_BODY()

	/** False when the instance has no platform input to record (commandlet, dedicated server, headless). */
	UPROPERTY()
	bool bAvailable = false;

	/** See UE::PlayerInputDebugger::EReplayState. */
	UPROPERTY()
	int32 State = 0;

	/** Recording or playback file path on the instance's disk. */
	UPROPERTY()
	FString File;

	UPROPERTY()
	double ElapsedSeconds = 0.0;

	/** Events recorded so far, or total events in the file being played. */
	UPROPERTY()
	int32 EventCount = 0;

	/** Playback only: events dispatched so far. */
	UPROPERTY()
	int32 EventsDispatched = 0;

	/** Recording only: true when events are sourced from the input-thread pipeline rather than the direct handler wrapper. */
	UPROPERTY()
	bool bPipelineSource = false;

	/** Non-zero while a delayed start counts down (any State - a pending playback can coexist with an active recording). */
	UPROPERTY()
	float PendingDelayRemainingSeconds = 0.0f;

	UPROPERTY()
	float PendingDelayTotalSeconds = 0.0f;

	/** Non-zero while a duration-limited recording runs: countdown until it stops itself. */
	UPROPERTY()
	float AutoStopRemainingSeconds = 0.0f;

	UPROPERTY()
	float AutoStopTotalSeconds = 0.0f;
};

/** Result of a replay command; Message carries the resolved file path on success or the failure reason. */
USTRUCT()
struct FPlayerInputDebuggerReplayCommandAck
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid CommandId;

	UPROPERTY()
	bool bSuccess = false;

	UPROPERTY()
	FString Message;
};

/* Streamed recording (target -> requesting tool)
 *
 * When a start-recording request sets bStreamToRequester, the target keeps NO
 * file: it streams recorded events to the requester, which writes the file on
 * its own disk (the Unreal-Insights "thin target, host owns the file" model).
 * One StreamBegin, then StreamBatch per frame carrying a contiguous Serial, then
 * one StreamEnd. Reliability is gap-detection (like Insights, no app-level
 * retransmit): the requester flags an incomplete file if a Serial never arrives.
 *****************************************************************************/

/** Opens a streamed recording on the requester; carries the target-authored header line. */
USTRUCT()
struct FPlayerInputDebuggerReplayStreamBegin
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid StreamId;

	/** Pre-serialized JSON header line (target's platform/display/input-thread state); written verbatim as line 1. */
	UPROPERTY()
	FString HeaderLine;

	/** Suggested base file name for the requester to write under (empty = requester generates a timestamped name). */
	UPROPERTY()
	FString SuggestedFileName;
};

/** One frame's worth of recorded event lines. Serial is contiguous from 0; a gap means a lost batch. */
USTRUCT()
struct FPlayerInputDebuggerReplayStreamBatch
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid StreamId;

	UPROPERTY()
	uint64 Serial = 0;

	/** Raw EventToJsonLine output (no [REC] prefix); appended to the file in order. */
	UPROPERTY()
	TArray<FString> Lines;
};

/** Finalizes a streamed recording; the requester verifies it received Serials 0..FinalSerial and TotalLines lines. */
USTRUCT()
struct FPlayerInputDebuggerReplayStreamEnd
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid StreamId;

	/** Last Serial sent (only meaningful when bAnyBatches). */
	UPROPERTY()
	uint64 FinalSerial = 0;

	UPROPERTY()
	int32 TotalLines = 0;

	/** False when the recording produced no events (so FinalSerial=0 is not mistaken for one batch). */
	UPROPERTY()
	bool bAnyBatches = false;
};

/**
 * Uploads a recording file from the tool to the targeted instance for cached
 * playback, so the operator does not have to place the file on the target's
 * disk (e.g. a console devkit). The tool reads its LOCAL file, base64-encodes
 * the bytes (ASCII, transport-safe) and sends this one message; the target
 * decodes it into its Saved/InputRecordings/Uploaded folder and, when
 * bPlayWhenComplete is set, plays it back. Sent as a single message - the UDP
 * transport segments/reassembles it reliably - with a size cap on both ends;
 * larger recordings should be referenced by a target-side path instead.
 */
USTRUCT()
struct FPlayerInputDebuggerReplayUpload
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid InstanceId;

	UPROPERTY()
	FGuid CommandId;

	/** Base name the cached file is written under (path components are stripped on the target). */
	UPROPERTY()
	FString FileName;

	/** Base64 of the recording file's raw bytes. */
	UPROPERTY()
	FString Base64Data;

	UPROPERTY()
	bool bPlayWhenComplete = true;

	/** Delay applied when playback starts after a successful upload. */
	UPROPERTY()
	float DelaySeconds = 0.0f;
};

/**
 * Live per-event feed, sent once per frame to the last tool that polled replay
 * status while recording or playback is active. Lines are prefixed [REC] /
 * [PLAY] and use the recording file's own JSON event schema. DroppedCount is
 * how many events exceeded the per-frame cap and were omitted from Lines.
 */
USTRUCT()
struct FPlayerInputDebuggerReplayEventFeed
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FString> Lines;

	UPROPERTY()
	int32 DroppedCount = 0;
};
