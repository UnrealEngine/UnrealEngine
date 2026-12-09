// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "InputCoreTypes.h"
#include "Math/IntPoint.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/Guid.h"
#include "PlayerInputDebuggerAnalysisTypes.h"
#include "PlayerInputDebuggerRecords.h"
#include "UObject/ObjectMacros.h"

#include "PlayerInputDebuggerScriptingTypes.generated.h"

/** Mirrors EInputDebugSessionState. */
UENUM(BlueprintType)
enum class EPlayerInputDebuggerSessionState : uint8
{
	/** No session, or the session was closed. */
	Disconnected,
	/** Subscribe request sent, waiting for the capture service to acknowledge. */
	Connecting,
	Connected,
	/** No traffic from the capture service for a while; recovers on its own when traffic resumes. */
	Lost,
};

/** Mirrors FInputReplayStatus::EState and UE::PlayerInputDebugger::EReplayState. */
UENUM(BlueprintType)
enum class EPlayerInputDebuggerReplayState : uint8
{
	Idle,
	Recording,
	Playing,
	/** A delayed recording start is counting down. */
	PendingRecord,
	/** A delayed playback start is counting down. */
	PendingPlayback,
};

/** A capture service instance (editor, PIE host, cooked client) that can be connected to. */
USTRUCT(BlueprintType)
struct FPlayerInputDebuggerInstanceInfo
{
	GENERATED_BODY()

	/** Pass to ConnectToInstance. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FGuid InstanceId;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FGuid SessionId;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString InstanceName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString SessionName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString ProjectName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString DeviceName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString PlatformName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString BuildConfiguration;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString TargetType;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bIsEditor = false;

	/** The instance is the process running the script. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bIsThisProcess = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 EngineVersion = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 NumPlayerControllers = 0;

	/** Slate routing events (key/pointer/analog, handler widget, reply) are captured. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bSupportsSlateEvents = false;

	/** Slate focus, navigation and cursor records and unhandled Slate events are captured. False for older instances. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bSupportsSlateRoutingEvents = false;

	/** Gameplay-side events (UPlayerInput keys, Enhanced Input actions, input component bindings) are captured. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bSupportsPlayerInputEvents = false;

	/** CommonUI input type / input mode / input config are reported in the global snapshot. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bSupportsCommonUI = false;

	/** The input component stack is reported in the global snapshot. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bSupportsInputComponentStack = false;
};

/**
 * Outcome of a command that runs synchronously in this process. Returned as a
 * struct rather than a bool plus out-string because Python drops the out
 * values of a false bool return, which would hide the failure reason.
 */
USTRUCT(BlueprintType)
struct FPlayerInputDebuggerCommandResult
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bSuccess = false;

	/** Resolved file path on success, failure reason otherwise. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString Message;
};

/** Input replay state of an instance (the connected one, or this process for the local replay functions). */
USTRUCT(BlueprintType)
struct FPlayerInputDebuggerReplayStatus
{
	GENERATED_BODY()

	/** False until the connected instance has answered a status poll, or when the instance cannot record input (commandlets, servers). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bAvailable = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	EPlayerInputDebuggerReplayState State = EPlayerInputDebuggerReplayState::Idle;

	/** File being recorded or played, resolved on the instance's disk. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString File;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	double ElapsedSeconds = 0.0;

	/** Events recorded so far, or events in the file being played. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 EventCount = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 EventsDispatched = 0;

	/** The recorder is sourcing events from the input-thread pipeline rather than wrapping the Slate message handler. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bPipelineSource = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	float PendingDelayRemainingSeconds = 0.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	float PendingDelayTotalSeconds = 0.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	float AutoStopRemainingSeconds = 0.0f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	float AutoStopTotalSeconds = 0.0f;
};

/** Which FGenericApplicationMessageHandler call a replay event re-issues. Order matches FInputEventPayload. */
UENUM(BlueprintType)
enum class EPlayerInputReplayEventType : uint8
{
	KeyChar,
	KeyDown,
	KeyUp,
	MouseDown,
	MouseUp,
	MouseDoubleClick,
	MouseWheel,
	MouseMove,
	RawMouseMove,
	CursorSet,
	ControllerAnalog,
	ControllerButton,
	BeginGesture,
	EndGesture,
	TouchGesture,
	NativeGesture,
	Touch,
	Motion,
	DeviceMappingChange,
	Flush,
};

/** Mirrors EInputEventChannel. */
UENUM(BlueprintType)
enum class EPlayerInputReplayChannel : uint8
{
	/** Keyboard/mouse/touch from the platform message pump; reaches Slate even when modal or unfocused. */
	Platform,
	/** Controller input; suppressed while a modal is up, the app is unfocused, or at a breakpoint. */
	Game,
};

/** Mirrors EGestureEvent. */
UENUM(BlueprintType)
enum class EPlayerInputReplayGesture : uint8
{
	None,
	Scroll,
	Magnify,
	Swipe,
	Rotate,
	LongPress,
	Pan,
	Tap,
	Flick,
};

/** Mirrors ENativeGesturePhase. */
UENUM(BlueprintType)
enum class EPlayerInputReplayGesturePhase : uint8
{
	Begin,
	Update,
	End,
};

/** Mirrors ETouchEventPhase. */
UENUM(BlueprintType)
enum class EPlayerInputReplayTouchPhase : uint8
{
	Started,
	Moved,
	Ended,
	ForceChanged,
	FirstMove,
};

/** Mirrors EInputFlushReason. */
UENUM(BlueprintType)
enum class EPlayerInputReplayFlushReason : uint8
{
	WindowDeactivated,
	ApplicationDeactivated,
	PlayerInputFlushed,
	Requested,
};

/**
 * One event of an input replay file, flattened so scripts can read and edit
 * it. Only the fields listed for the event's Type are meaningful; the rest
 * keep their defaults and are ignored when the event is written back.
 *
 *   KeyChar              Character, bRepeat
 *   KeyDown / KeyUp      KeyCode, CharacterCode, bRepeat
 *   MouseDown / DoubleClick  MouseButton, bHasCursorPosition, CursorPosition (bHadWindow)
 *   MouseUp              MouseButton, bHasCursorPosition, CursorPosition
 *   MouseWheel           WheelDelta, bHasCursorPosition, CursorPosition
 *   MouseMove            bHasCursorPosition, CursorPosition (not saved to file; playback uses CursorSnapshot)
 *   RawMouseMove         RawMouseDelta
 *   ControllerAnalog     GamepadKeyName, AnalogValue, PlatformUserId, InputDeviceId
 *   ControllerButton     GamepadKeyName, bPressed, bRepeat, PlatformUserId, InputDeviceId
 *   TouchGesture         Gesture, GestureDelta, WheelDelta, bIsDirectionInvertedFromDevice
 *   NativeGesture        GesturePhase, Gesture, GestureDelta, GestureValue, bIsDirectionInvertedFromDevice, PlatformUserId, InputDeviceId
 *   Touch                TouchPhase, TouchLocation, TouchForce, TouchIndex, PlatformUserId, InputDeviceId (bHadWindow on Started)
 *   Motion               Tilt, RotationRate, Gravity, Acceleration, PlatformUserId, InputDeviceId
 *   DeviceMappingChange  InputDeviceId, PlatformUserId (new owner), PreviousPlatformUserId, ConnectionState, ConsumerSequence
 *   Flush                FlushReason
 *   CursorSet / BeginGesture / EndGesture  no payload
 */
USTRUCT(BlueprintType)
struct FPlayerInputReplayEvent
{
	GENERATED_BODY()

	/** Seconds since the recording started, finite and >= 0. Playback schedules on wall time, so editing this retimes the event. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	double TimeSeconds = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	EPlayerInputReplayEventType Type = EPlayerInputReplayEventType::KeyDown;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	EPlayerInputReplayChannel Channel = EPlayerInputReplayChannel::Platform;

	/** Human-readable one-line summary; filled on load, ignored on save. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString Description;

	/** The event as stored in the file (one JSON object); filled on load, ignored on save. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString JsonLine;

	/**
	 * Desktop cursor position sampled when the event was recorded. Playback
	 * moves the OS cursor here before dispatching events whose payload has no
	 * position, because Slate reads the live cursor for those.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	bool bHasCursorSnapshot = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	FVector2D CursorSnapshot = FVector2D::ZeroVector;

	/** The recorded call targeted a platform window; playback substitutes the active top-level window. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	bool bHadWindow = false;

	/** A single character. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Keyboard")
	FString Character;

	/** Platform virtual key code. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Keyboard")
	int32 KeyCode = 0;

	/** Unsigned 32-bit character code, widened because Blueprint has no uint32. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Keyboard")
	int64 CharacterCode = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Keyboard")
	bool bRepeat = false;

	/** One of the mouse button keys, or Invalid. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Mouse")
	FKey MouseButton;

	/** False for the positionless handler overloads, which resolve against the live OS cursor. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Mouse")
	bool bHasCursorPosition = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Mouse")
	FVector2D CursorPosition = FVector2D::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Mouse")
	float WheelDelta = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Mouse")
	FIntPoint RawMouseDelta = FIntPoint::ZeroValue;

	/** FGamepadKeyNames entry, e.g. Gamepad_FaceButton_Bottom. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Controller")
	FName GamepadKeyName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Controller")
	bool bPressed = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Controller")
	float AnalogValue = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Device")
	int32 PlatformUserId = INDEX_NONE;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Device")
	int32 InputDeviceId = INDEX_NONE;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Device")
	int32 PreviousPlatformUserId = INDEX_NONE;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Device")
	EInputDebugDeviceConnectionState ConnectionState = EInputDebugDeviceConnectionState::Unknown;

	/** Orders device mapping changes across threads; unsigned 64-bit in the file, so values past INT64_MAX do not round-trip. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Device")
	int64 ConsumerSequence = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Gesture")
	EPlayerInputReplayGesture Gesture = EPlayerInputReplayGesture::None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Gesture")
	EPlayerInputReplayGesturePhase GesturePhase = EPlayerInputReplayGesturePhase::Begin;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Gesture")
	FVector2D GestureDelta = FVector2D::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Gesture")
	float GestureValue = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Gesture")
	bool bIsDirectionInvertedFromDevice = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Touch")
	EPlayerInputReplayTouchPhase TouchPhase = EPlayerInputReplayTouchPhase::Started;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Touch")
	FVector2D TouchLocation = FVector2D::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Touch")
	float TouchForce = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Touch")
	int32 TouchIndex = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Motion")
	FVector Tilt = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Motion")
	FVector RotationRate = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Motion")
	FVector Gravity = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Motion")
	FVector Acceleration = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger|Flush")
	EPlayerInputReplayFlushReason FlushReason = EPlayerInputReplayFlushReason::Requested;
};

/** The metadata line at the top of a replay file. */
USTRUCT(BlueprintType)
struct FPlayerInputReplayFileHeader
{
	GENERATED_BODY()

	/** Schema version; files newer than this build supports fail to load. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	int32 Version = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	FString BuildVersion;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	FString Platform;

	/** ISO-8601 UTC. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	FString RecordedAtUtc;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	bool bInputThreadWasRunning = false;

	/** For diagnosing coordinate mismatches when playing back on a different display. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	FIntPoint PrimaryDisplaySize = FIntPoint::ZeroValue;
};

/** A whole input replay file. */
USTRUCT(BlueprintType)
struct FPlayerInputReplayFile
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	FPlayerInputReplayFileHeader Header;

	/** Recording order, which is also TimeSeconds order. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player Input Debugger")
	TArray<FPlayerInputReplayEvent> Events;

	/** Lines that were not a valid event (malformed, truncated by a crash, or from a newer build); playback skips them too. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 SkippedLineCount = 0;
};
