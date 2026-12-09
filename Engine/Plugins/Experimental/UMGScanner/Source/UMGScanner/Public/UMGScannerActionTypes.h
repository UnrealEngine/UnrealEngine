// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/SlateWrapperTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "StructUtils/PropertyBag.h"
#include "UMGScannerConnectionTypes.h"
#include "UObject/NameTypes.h"

#include "UMGScannerActionTypes.generated.h"

class UWidget;

/** What an action will run, as far as it can be read. Nothing here is interpreted. */
USTRUCT(BlueprintType)
struct FUMGScannerExpectedOutcome
{
	GENERATED_BODY()

	/**
	 * The function the action runs: the first listener of the delegate the action fires, else the handler its widget's contributor names
	 * (an input binding's handler, a Blueprint override the action calls). Unset when there is neither.
	 * On a dialog's buttons it may only relay to a delegate the dialog's opener supplied.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TOptional<FUMGScannerHandlerInfo> Handler;

	/** Native listeners (AddUObject, lambdas) that reflection can't name, so Handler doesn't show them. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	bool bHasNativeListeners = false;
};

/**
 * Names an action the way the engine does: an input binding's action name, or the widget function
 * or delegate the interaction runs (OnClicked, SetIsChecked, ShiftTextRight, SetSelectedItem).
 * The action is what the player's input does. Calling the named function isn't always the same:
 * SetIsChecked and SetText change the value without broadcasting OnCheckStateChanged or OnTextCommitted,
 * so the expected outcome's handler doesn't run.
 */
USTRUCT(BlueprintType)
struct FUMGScannerActionName
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	FName Name;

	/** For a value-entry action, the widget's current value, with the function parameter's name and type. Unset when the action takes no value. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TOptional<FInstancedPropertyBag> Argument;
};

/**
 * A widget that owns an action, whether or not it has a label or name, or a widget listed to place owners
 * (an ancestor with a label, designer name or item count). Widgets are a flat array in
 * pre-order: ParentIndex is always lower than the widget's own index.
 */
USTRUCT(BlueprintType)
struct FUMGScannerWidgetInfo
{
	GENERATED_BODY()

	/** INDEX_NONE for a root. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	int32 ParentIndex = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	int32 Depth = 0;

	/** The UMG class, not the Slate type, as its path after the last '/', for example "WBP_Foo.WBP_Foo_C" or "UMG.Button". */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	FString Class;

	/** The designer name. Unset for widgets created at runtime, whose generated names are never used. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TOptional<FName> Name;

	/** The text the player sees. Unset when the widget shows none. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TOptional<FText> Label;

	/**
	 * A WidgetHelper ref for the widget's Slate widget, which GetActions accepts and other tools can act on.
	 * Empty when the widget has no Slate widget.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	FString Ref;

	/**
	 * Whether navigation (accept, arrows) can reach the widget: SWidget::SupportsKeyboardFocus, unless the widget's contributor reads it elsewhere
	 * because its own Slate widget only wraps the focusable one. False when there is no widget. Input bindings run without focus.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	bool bSupportsKeyboardFocus = false;

	/** The number of items in a list that has items it can't identify. Unset for anything else. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TOptional<int32> ItemCount;

	/** The actions inside this nested user widget, which GetActions on it lists. 0 for owners in the asked widget's own tree. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	int32 NestedActionCount = 0;

	/**
	 * What is wired to the widget: Blueprint delegates with listeners, plus what scan extensions add
	 * (MVVM events, input bindings the widget registered).
	 * Bindings that carry data into the widget are left out.
	 * One action runs only the connection its Handler names; the others fire on other interactions.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TArray<FUMGScannerConnection> Connections;
};

/** An engine state of a widget that bears on its actions, as the widget's contributor or a scan extension reads it. */
USTRUCT(BlueprintType)
struct FUMGScannerWidgetState
{
	GENERATED_BODY()

	/** The engine getter the state is read from, such as IsInteractionEnabled or GetLocked. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	FName Name;

	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	bool bValue = false;

	/** Whether the state's current value stops the widget's actions from running, which makes them unavailable. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	bool bBlocksActions = false;
};

/** The engine states that decide whether an action can run now. Nothing here is interpreted beyond bAvailable. */
USTRUCT(BlueprintType)
struct FUMGScannerActionAvailability
{
	GENERATED_BODY()

	/** The acted-on widget's own visibility. It covers hit-testability. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	ESlateVisibility Visibility = ESlateVisibility::Visible;

	/** UWidget::GetIsEnabled of the widget itself. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	bool bIsEnabled = true;

	/** True if an ancestor is disabled. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	bool bParentDisabled = false;

	/** The widget's states that its contributor and the scan extensions report. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TArray<FUMGScannerWidgetState> States;

	/**
	 * True when nothing above blocks the action: the widget and its ancestors are visible, hit-testable and enabled, and no state
	 * blocks actions. A self hit-test invisible ancestor or user widget doesn't block, as the widgets below it still take input.
	 * An input-bound action's contributor decides it instead, from whether the input system processes the binding now,
	 * which can be true even when its widget can't be reached.
	 * An available press of a widget whose own action merged into this one also makes it available.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	bool bAvailable = false;
};

/** One way to run an action: a key press, or a press of a widget that displays the action. */
USTRUCT(BlueprintType)
struct FUMGScannerActionTrigger
{
	GENERATED_BODY()

	/** The key to press, as FKey::ToString names it (Enter, Gamepad_FaceButton_Bottom). Unset for a display widget's trigger. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TOptional<FString> Key;

	/** Seconds the key must be held. Unset for a plain press. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TOptional<float> HoldTime;

	/** The owner of a widget whose press runs the action, such as a button that displays an input binding. Unset for a key trigger. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TOptional<int32> DisplayWidgetOwnerIndex;

	/**
	 * Whether this trigger would run the action now. A key trigger follows the action's route and needs the key to belong to the current
	 * input type. A press trigger follows its own widget.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	bool bAvailable = false;
};

/**
 * Something a player does with a widget that has an effect. Its kind is not stored: an input-bound
 * action is named by its binding, a widget-bound or value-entry action by the widget function it runs.
 */
USTRUCT(BlueprintType)
struct FUMGScannerAction
{
	GENERATED_BODY()

	/** Index into FUMGScannerActionList::Widgets. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	int32 OwnerIndex = INDEX_NONE;

	/** For a value-entry action the argument holds the widget's current value, under the function's parameter name. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	FUMGScannerActionName Name;

	/** The binding's display name. Unset for widget-bound actions and bindings without one. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TOptional<FText> Label;

	/** Key presses and display widgets that run the action. Empty for an action that is only run through its widget. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TArray<FUMGScannerActionTrigger> Triggers;

	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	FUMGScannerActionAvailability Availability;

	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	FUMGScannerExpectedOutcome ExpectedOutcome;
};

/** What a widget offers, up to its nested user widgets, grouped under their owners. */
USTRUCT(BlueprintType)
struct FUMGScannerActionList
{
	GENERATED_BODY()

	/** Every action owner, each with its own Ref, and the labelled or named ancestors that place them, pre-order. */
	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TArray<FUMGScannerWidgetInfo> Widgets;

	UPROPERTY(BlueprintReadOnly, Category = "UMGScanner")
	TArray<FUMGScannerAction> Actions;
};
