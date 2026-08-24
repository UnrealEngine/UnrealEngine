// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "CommonUIToolsetTypes.generated.h"

UENUM()
enum class ECommonUIToolsetEventType : uint8
{
	/** UCommonActivatableWidget activated (UCommonActivatableWidget::OnAnyActivationChanged). */
	Activated,
	/** UCommonActivatableWidget deactivated. */
	Deactivated,
	/** UCommonActivatableWidget::OnRebuilding. */
	WidgetRebuilt,
	/** Router OnActiveInputModeChanged (payload: new ECommonInputMode). */
	InputModeChanged,
	/** Router OnActiveInputConfigChanged (payload: input config summary). */
	InputConfigChanged,
	/** UCommonInputSubsystem::OnInputMethodChangedNative (payload: new input type). */
	InputMethodChanged,
	/** Container OnDisplayedWidgetChanged (payload: new displayed widget). */
	DisplayedWidgetChanged,
	/** Container OnTransitioningChanged (payload: "true"/"false"). */
	TransitioningChanged,
	/**
	 * CommonUI moved focus on an activatable's behalf
	 * (UCommonUIActionRouterBase::OnAnyFocusRedirected; payload: "<from> -> <to> (<reason>)").
	 */
	FocusRedirected
};

/**
 * Identifies a local player in a way that survives other players joining and leaving.
 */
USTRUCT(BlueprintType)
struct FCommonUIPlayerId
{
	GENERATED_BODY()

	// PIE instance owning the player, INDEX_NONE outside PIE.
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	int32 PIEInstance = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FPlatformUserId PlatformUser;

	bool IsValid() const
	{
		return PlatformUser.IsValid();
	}

	/** "PIE0:User1", or "User1" outside PIE. For menu entries and log rows naming a player that has left. */
	FString ToString() const;

	friend bool operator==(const FCommonUIPlayerId& Lhs, const FCommonUIPlayerId& Rhs)
	{
		return Lhs.PIEInstance == Rhs.PIEInstance && Lhs.PlatformUser == Rhs.PlatformUser;
	}

	friend bool operator!=(const FCommonUIPlayerId& Lhs, const FCommonUIPlayerId& Rhs)
	{
		return !(Lhs == Rhs);
	}

	friend uint32 GetTypeHash(const FCommonUIPlayerId& PlayerId)
	{
		return HashCombine(::GetTypeHash(PlayerId.PIEInstance), GetTypeHash(PlayerId.PlatformUser));
	}
};

/** One root node of a player's activatable tree (mirror of UCommonUIActionRouterBase::FDebugRootNodeInfo). */
USTRUCT(BlueprintType)
struct FCommonUIRootNodeInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString WidgetName;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString ClassName;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	int32 PaintLayer = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bIsActivated = false;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bIsActiveRoot = false;
};

/** A direct child node under an action-domain root (mirror of FDebugChildNodeInfo). */
USTRUCT(BlueprintType)
struct FCommonUIChildNodeInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString WidgetName;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString ClassName;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bIsActivated = false;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bIsReceivingInput = false;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	int32 NumActionBindings = 0;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	TArray<FString> ActionBindingNames;
};

/** An action-domain root node with one level of children (mirror of FDebugActionDomainRootInfo). */
USTRUCT(BlueprintType)
struct FCommonUIDomainRootInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString DomainName;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString RootWidgetName;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString RootClassName;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	int32 PaintLayer = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bIsActivated = false;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bIsActiveActionDomainRoot = false;

	/** Class name of the leafmost active widget within this root; empty if none or root not active. */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString LeafmostClassName;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	int32 NumActionBindings = 0;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	TArray<FString> ActionBindingNames;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	TArray<FCommonUIChildNodeInfo> Children;
};

/** Full snapshot of one player's activatable tree. */
USTRUCT(BlueprintType)
struct FCommonUITreeSnapshot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	int32 LocalPlayerIndex = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bActivatableTreeEnabled = true;

	/** Game, Menu or All. */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString ActiveInputMode;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString LeafmostWidgetName;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString LeafmostWidgetClass;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString ActionDomainTableName;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	TArray<FCommonUIRootNodeInfo> RootNodes;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	TArray<FCommonUIDomainRootInfo> ActionDomainRoots;

	/** Full-depth indented tree text captured from CommonUI.DumpActivatableTree; empty when bIncludeFullDump=false. */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString FullTreeDump;
};

/** Live input-routing state for one player: everything that governs whether input reaches game vs UI. */
USTRUCT(BlueprintType)
struct FCommonUIInputRoutingState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	int32 LocalPlayerIndex = INDEX_NONE;

	/** Game, Menu or All. */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString ActiveInputMode;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bCanProcessNormalGameInput = false;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bActivatableTreeEnabled = true;

	/** False when the router has never applied an input config; the config fields below are then defaults. */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bInputConfigSet = false;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString MouseCaptureMode;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString MouseLockMode;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bHideCursorDuringViewportCapture = false;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bIgnoreMoveInput = false;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bIgnoreLookInput = false;

	/** True when the viewport client drops all input before it reaches the player controller,
	 *  which no amount of CommonUI state can compensate for. */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bViewportIgnoringInput = false;

	/** APlayerController::InputEnabled(); false means the controller consumes nothing regardless of routing. */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bPlayerControllerInputEnabled = true;

	/** The controller's actual accumulated ignore-move state. Diverges from bIgnoreMoveInput when
	 *  something other than the active input config (stasis, a gameplay system) also pushed an ignore. */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bPlayerControllerMoveInputIgnored = false;

	/** The controller's actual accumulated ignore-look state; see bPlayerControllerMoveInputIgnored. */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bPlayerControllerLookInputIgnored = false;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bShowMouseCursor = false;

	/** MouseAndKeyboard, Gamepad or Touch. */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString CurrentInputType;

	/** Active input type locks as "Reason=Type" strings (from UCommonInputSubsystem::GetCurrentInputLocks). */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	TArray<FString> InputTypeLocks;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bInputMethodThrashing = false;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	TArray<FString> HeldKeys;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString LeafmostWidgetClass;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString FocusedSlateWidgetType;

	/**
	 * Focused widget as the Widget Reflector names it ("WBP_Asset [WidgetName]"), empty when nothing
	 * is focused. The Slate type alone rarely identifies anything: a screen full of SButtons all
	 * report "SButton", so this is what a reader can actually search for in an asset.
	 */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString FocusedWidgetDebugName;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString FocusedSlateWidgetLocation;
};

/** One action binding currently active for a player. */
USTRUCT(BlueprintType)
struct FCommonUIActionBindingInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	int32 LocalPlayerIndex = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString ActionName;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString BoundWidgetName;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString InputMode;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bConsumesInput = true;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bIsPersistent = false;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bDisplayInActionBar = false;

	/** FUIActionBinding::ToDebugString() - includes key mappings and hold state. */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString DebugString;
};

/** Where Slate focus is for a player, and where CommonUI intends it to be. */
USTRUCT(BlueprintType)
struct FCommonUIFocusState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	int32 LocalPlayerIndex = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString FocusedSlateWidgetType;

	/**
	 * Focused widget as the Widget Reflector names it ("WBP_Asset [WidgetName]"), empty when nothing
	 * is focused.
	 *
	 * Unlike FocusedUMGWidgetName this needs no owning activatable, so it still identifies focus that
	 * has landed outside the CommonUI tree - which is where naming the widget matters most, since
	 * nothing else in this struct can then place it.
	 */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString FocusedWidgetDebugName;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString FocusedSlateWidgetLocation;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString FocusedOwningActivatableClass;

	/**
	 * Object name of the activatable that owns focus, which is what the tree dump keys nodes by.
	 *
	 * The class name alone cannot identify a node: a designer-renamed widget reports an object name
	 * unrelated to its class ("MyLoadouts_Categories" for a WBP_LoadoutScrollingList_C), so anything
	 * correlating focus against the tree needs this rather than guessing from the class.
	 */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString FocusedOwningActivatableName;

	/**
	 * Variable name of the UMG widget backing the focused Slate widget, empty when there is none.
	 *
	 * Only widgets built from a UWidget have one: focus can land on a bare Slate widget created in
	 * C++, in which case FocusedSlateWidgetType is the only identification available.
	 */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString FocusedUMGWidgetName;

	/** Class of the UMG widget named by FocusedUMGWidgetName, empty under the same conditions. */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString FocusedUMGWidgetClass;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString LeafmostWidgetClass;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString DesiredFocusTargetName;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString ActiveInputMode;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString CurrentInputType;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bFocusedWidgetInActiveRoot = false;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bFocusedWidgetInLeafmostHierarchy = false;
};

/** One logged activation/routing event. */
USTRUCT(BlueprintType)
struct FCommonUIEvent
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	int64 Seq = 0;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	int64 FrameCounter = 0;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	double TimeSeconds = 0.0;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FCommonUIPlayerId PlayerId;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	ECommonUIToolsetEventType EventType = ECommonUIToolsetEventType::Activated;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString WidgetName;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString WidgetClass;

	/** Event-specific detail: new input mode/type, input config string, displayed widget, etc. */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString Payload;

	/** Leafmost activatable class at the time of the event (routing context). */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	FString LeafmostWidgetClass;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	TArray<FString> Callstack;

	// Raw return addresses captured cheaply at log time; symbolicated lazily at query
	// time. Intentionally NOT a UPROPERTY (not reflected/serialized/exposed to MCP) but
	// copies with the struct through the ring buffer. (Same pattern as FNavLogRecord.)
	TArray<uint64> CallstackAddrs;
};

/** Event logger status. */
USTRUCT(BlueprintType)
struct FCommonUIEventLoggerStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	bool bLogging = false;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	int32 EventCount = 0;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	int32 DroppedCount = 0;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	double FirstTimeSeconds = 0.0;

	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	double LastTimeSeconds = 0.0;

	/** Routers currently subscribed (one per local player with a router). */
	UPROPERTY(BlueprintReadOnly, Category="CommonUIToolset")
	int32 SubscribedPlayerCount = 0;
};

namespace CommonUIToolsetTypes
{
	/** Stable wire name for an event type; also the value accepted by the EventTypeFilter params. */
	const TCHAR* EventTypeName(ECommonUIToolsetEventType Type);

	/** Parse an EventTypeFilter string (case-insensitive). Returns false if it names no event type. */
	bool ParseEventType(const FString& Text, ECommonUIToolsetEventType& OutType);

	/** Comma-separated list of every accepted EventTypeFilter value, for error messages. */
	FString AllEventTypeNames();

	static const int32 DefaultEventBufferSize = 8192;

	static const uint32 MaxEventBufferSize = 1048576;
}
