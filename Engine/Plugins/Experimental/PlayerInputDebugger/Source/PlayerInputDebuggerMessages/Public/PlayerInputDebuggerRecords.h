// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "InputCoreTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPath.h"
#include "PlayerInputDebuggerRecords.generated.h"

/**
 * Serializable record types shared between the in-game capture service
 * (PlayerInputDebuggerCapture) and the debugger UI (PlayerInputDebuggerUI),
 * whether the UI is hosted in the editor or in the standalone
 * PlayerInputDebugger program.
 *
 * These structs travel over the message bus, so they must not hold object
 * pointers. Asset references are carried as FSoftObjectPath so an editor-hosted
 * UI can offer "open asset" navigation, and engine enums that are not UENUMs
 * are mirrored here (value-asserted against the engine enums in the capture
 * module) or carried as ordinal + display string.
 *
 * They are also the script-facing data model: every type is BlueprintType with
 * read-only properties so Python and Blueprints (PlayerInputDebuggerScripting)
 * read the same records the debugger UI displays. Fields whose types Blueprint
 * cannot represent (uint32) stay Python-visible through VisibleAnywhere and
 * get a Blueprint accessor in the scripting library.
 */

/** Which capture hook produced an event record. */
UENUM(BlueprintType)
enum class EInputDebugEventSource : uint8
{
	/** FSlateDebugging::InputEvent */
	Slate,
	/** FSlateDebugging::MouseCaptureEvent */
	SlateMouseCapture,
	/** FSlateDebugging::PreProcessInputEvent (a Slate IInputProcessor consumed an event) */
	SlatePreProcess,
	/** UE::Input::FPlayerInputDebugging::OnPlayerInputEventExecuted */
	Player,
	/** Flush marker from UE::Input::FPlayerInputDebugging::OnPlayerInputFlushed */
	PlayerFlush,
	/** Device connection change from IPlatformInputDeviceMapper::OnInputDeviceConnectionChange */
	DeviceConnection,
	/** Device pairing change from IPlatformInputDeviceMapper::OnInputDevicePairingChange */
	DevicePairing,

	// Values below were added after the first protocol release. Enums travel by name
	// and a tool that does not know a name silently reads the default (Slate), so the
	// capture service only sends these to tools that set
	// EToolFeature::SlateRoutingSources. Instances that emit them advertise
	// ECapability::SlateRoutingEvents. New sources need the same treatment.

	/** FSlateDebugging::FocusEvent (focus changing / lost / received) */
	SlateFocus,
	/** FSlateDebugging::AttemptNavigationEvent (a widget asked Slate to navigate focus) */
	SlateNavigation,
	/** FSlateDebugging::CursorChangedEvent (a widget answered the cursor query) */
	SlateCursor,
};

/**
 * Mirror of ETriggerEvent (EnhancedInput). Mirrored so the UI and Messages
 * modules do not need an EnhancedInput dependency. Values are asserted to
 * match in the capture module.
 */
UENUM(BlueprintType)
enum class EInputDebugTriggerEvent : uint8
{
	None      = 0,
	Triggered = (1 << 0),
	Started   = (1 << 1),
	Ongoing   = (1 << 2),
	Canceled  = (1 << 3),
	Completed = (1 << 4),
};

/** Mirror of EMappingContextInputModeFilterOptions (EnhancedInput). */
UENUM(BlueprintType)
enum class EInputDebugMappingContextFilterOptions : uint8
{
	UseProjectDefaultQuery,
	UseCustomQuery,
	DoNotFilter,
};

/** Mirror of EMappingContextRegistrationTrackingMode (EnhancedInput). */
UENUM(BlueprintType)
enum class EInputDebugRegistrationTrackingMode : uint8
{
	Untracked,
	CountRegistrations,
};

/** Mirror of EInputDeviceConnectionState (ApplicationCore). */
UENUM(BlueprintType)
enum class EInputDebugDeviceConnectionState : uint8
{
	Invalid,
	Unknown,
	Disconnected,
	Connected,
};

/** Mirror of EHardwareDevicePrimaryType (Engine). */
UENUM(BlueprintType)
enum class EInputDebugHardwareDeviceType : uint8
{
	Unspecified,
	KeyboardAndMouse,
	Gamepad,
	Touch,
	MotionTracking,
	RacingWheel,
	FlightStick,
	Camera,
	Instrument,
	CustomTypeA,
	CustomTypeB,
	CustomTypeC,
	CustomTypeD,
};

/** A single entry in the combined input event log. */
USTRUCT(BlueprintType)
struct FInputDebugEventRecord
{
	GENERATED_BODY()

	/** GFrameNumber on the captured instance when the event fired. */
	UPROPERTY(VisibleAnywhere, Category = "Player Input Debugger")
	uint32 FrameNumber = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	EInputDebugEventSource Source = EInputDebugEventSource::Slate;

	// ── Slate fields ─────────────────────────────────────────────────────────

	/**
	 * Per-source Slate enum ordinal: ESlateDebuggingInputEvent (Slate, SlatePreProcess), ESlateDebuggingFocusEvent (SlateFocus),
	 * EUINavigation (SlateNavigation), EMouseCursor::Type (SlateCursor). The value comes
	 * from the captured process's engine build and may not match the tool's; prefer SlateEventTypeText for display.
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	uint8 SlateEventTypeOrdinal = 0;

	/** Display name of the Slate event type, resolved on the capture side. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString SlateEventTypeText;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FKey Key;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	float RawValue = 0.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString HandlerWidgetType;

	/** Nearest UUserWidget class name, if any. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString UserWidgetName;

	/** Blueprint asset (ClassGeneratedBy) of the nearest UUserWidget, for editor navigation. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FSoftObjectPath UserWidgetAssetPath;

	/** Title of the top-level window the event was routed to. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString RoutedWindowTitle;

	/**
	 * The event's target or handler widget lives under a widget tagged with
	 * UE::PlayerInputDebugger::DebuggerUIWidgetTag, i.e. the debugger UI running in
	 * the captured process generated it. Only set when that process runs the debugger UI
	 * itself (for example the editor's debugger tab capturing PIE).
	 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bRoutedToDebuggerUI = false;

	/** SlateFocus: widget that had focus before the change. SlateNavigation: widget the navigation started from. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString SourceWidgetType;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString AdditionalContent;

	/** Slate: a widget handled the event (false = no widget handled it; Slate may still have consumed it outside the widget path, e.g. an unhandled-key handler or drag-drop cancel); SlateMouseCapture: true=captured, false=lost; SlateNavigation: a destination widget was found. Always true for SlatePreProcess, SlateFocus and SlateCursor. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bReplyHandled = false;

	/** Slate user index the event was routed for (all Slate sources but SlateCursor, whose query Slate doesn't attribute to a user); INDEX_NONE otherwise. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 SlateUserIndex = INDEX_NONE;

	// ── SlatePreProcess fields ───────────────────────────────────────────────

	/** Debug name of the IInputProcessor that consumed the event. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString PreprocessorName;

	// ── Player fields ────────────────────────────────────────────────────────

	/** Capture-side handle of the owning player controller (see FInputDebugPlayerControllerInfo). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 PlayerControllerId = INDEX_NONE;

	/** PC that owns the PlayerInput; empty for Slate events. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString PlayerControllerName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString ActionName;

	/** UInputAction asset path; only set for Enhanced Input actions. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FSoftObjectPath ActionAssetPath;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString InputComponentName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 InputComponentPriority = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString OwnerName;

	/** Blueprint asset of the input component's owner, for editor navigation. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FSoftObjectPath OwnerAssetPath;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString ListeningObjectName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FSoftObjectPath ListeningObjectAssetPath;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FVector InputValue = FVector::ZeroVector;

	// ── Flush fields ─────────────────────────────────────────────────────────

	/** Blueprint VM callstack captured when the flush happened; empty if not invoked from script. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString ScriptCallstack;

	// ── Input device fields ──────────────────────────────────────────────────
	// Device events: the device that changed. Slate / SlatePreProcess events: the
	// device the FInputEvent came from, resolved through FInputDeviceRegistry.

	/** FInputDeviceId internal id; INDEX_NONE when the event carried no device. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 InputDeviceId = INDEX_NONE;

	/** FPlatformUserId internal id the device is (now) assigned to. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 PlatformUserId = INDEX_NONE;

	/** DevicePairing only: FPlatformUserId internal id the device was paired to before the change. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 PreviousPlatformUserId = INDEX_NONE;

	/** FInputDeviceDescriptor::InputDeviceName; NAME_None when the device is not in the registry. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FName InputClassName;

	/** FInputDeviceDescriptor::HardwareDeviceIdentifier; NAME_None when the device is not in the registry. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FName HardwareDeviceIdentifierName;

	/** DeviceConnection only: the connection state the device changed to. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	EInputDebugDeviceConnectionState DeviceConnectionState = EInputDebugDeviceConnectionState::Unknown;
};

/** One input hardware device known to the captured instance. */
USTRUCT(BlueprintType)
struct FInputDebugDeviceRecord
{
	GENERATED_BODY()

	/** FPlatformUserId internal id. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 PlatformUserId = INDEX_NONE;

	/** FInputDeviceId internal id. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 InputDeviceId = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FName InputClassName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FName HardwareDeviceIdentifierName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	EInputDebugHardwareDeviceType PrimaryDeviceType = EInputDebugHardwareDeviceType::Unspecified;

	/** EHardwareDeviceSupportedFeatures::Type mask. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 SupportedFeaturesMask = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	EInputDebugDeviceConnectionState ConnectionState = EInputDebugDeviceConnectionState::Unknown;

	/** True while a simulated descriptor override is active on this device. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bHasSimulatedDescriptor = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FName SimulatedInputClassName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FName SimulatedHardwareIdentifierName;
};

/** A hardware device identifier that can be used as a simulated descriptor. */
USTRUCT(BlueprintType)
struct FInputDebugHardwareDeviceOption
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FName InputClassName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FName HardwareDeviceIdentifierName;
};

/** Identifies one player controller on the captured instance. */
USTRUCT(BlueprintType)
struct FInputDebugPlayerControllerInfo
{
	GENERATED_BODY()

	/** Capture-side stable handle (UObject unique id); used to target snapshots and commands. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 PlayerControllerId = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString DisplayName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString WorldName;

	/** PIE instance index, or INDEX_NONE outside PIE. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 PIEInstance = INDEX_NONE;

	/** True for locally controlled player controllers (the ones with input). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bIsLocalController = false;

	/** FPlatformUserId internal id of the owning local player, or INDEX_NONE. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 PlatformUserId = INDEX_NONE;
};

/** One applied Input Mapping Context in the Enhanced Input snapshot. */
USTRUCT(BlueprintType)
struct FInputDebugMappingContextRow
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString ContextName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FSoftObjectPath ContextAssetPath;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 Priority = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	EInputDebugMappingContextFilterOptions FilterOptions = EInputDebugMappingContextFilterOptions::UseProjectDefaultQuery;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	EInputDebugRegistrationTrackingMode RegTrackingMode = EInputDebugRegistrationTrackingMode::Untracked;

	/** Description of the input mode gameplay tag query, already resolved to text. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString ModeQueryText;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bShouldApplyModeFilter = false;

	/** Only meaningful when bShouldApplyModeFilter is true. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bPassesModeFilter = false;
};

/** One action key mapping in the Enhanced Input snapshot. */
USTRUCT(BlueprintType)
struct FInputDebugActionRow
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString ActionName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FSoftObjectPath ActionAssetPath;

	/** Index into FPlayerInputDebuggerEnhancedInputSnapshot::Contexts of the owning IMC. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 OwningContextIndex = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FKey BoundKey;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	EInputDebugTriggerEvent TriggerEvent = EInputDebugTriggerEvent::None;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString ValueText;
};

/** Mappable key profile state for the targeted player. */
USTRUCT(BlueprintType)
struct FInputDebugKeyProfileInfo
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString ActiveProfileId;

	/** False when the player has no UEnhancedInputUserSettings. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bUserSettingsAvailable = false;
};

/** One entry of the player controller's input component stack. */
USTRUCT(BlueprintType)
struct FInputDebugStackRow
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	int32 Priority = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString ComponentName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	FString OwnerName;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Player Input Debugger")
	bool bIsBlockingComponent = false;
};
