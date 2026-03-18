// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/UToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetImage.h"
#include "Widgets/SWidget.h"

#include "SlateInspectorToolset.generated.h"

/** Describes a single form field for the FillForm tool. */
USTRUCT(BlueprintType)
struct FSlateInspectorFormField
{
	GENERATED_BODY()

	/** The ref identifier of the form field widget. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspector")
	FString Ref;

	/** The value to set. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspector")
	FString Value;

	/** The type of field: "textbox", "checkbox", "combobox", or "slider". */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspector")
	FString FieldType;
};

/**
 * Playwright-style Slate UI automation toolset.
 *
 * Exposes snapshot, screenshot, and interaction tools for driving the
 * Unreal Editor UI programmatically.  Registered via UToolsetRegistry
 * so the ModelContextProtocol plugin picks them up automatically.
 *
 * Input simulation uses direct Slate event APIs (ProcessKeyCharEvent,
 * ProcessMouseButtonDownEvent, etc.) rather than the AutomationDriver,
 * because AutomationDriver's synchronous API seems to deadlock when called
 * from the game thread (which is where MCP tool calls execute).
 */
UCLASS(BlueprintType, MinimalAPI)
class USlateInspectorToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:

	/** Capture a Slate UI accessibility snapshot. Use this BEFORE any other SlateInspector
	 * tool -- it returns the refs needed by Click, Type, Hover, Screenshot, etc.
	 * IMPORTANT: Every Snapshot call resets ALL refs. Never reuse refs from a prior Snapshot.
	 * @param Ref                      Subtree root ref (from most recent Snapshot). Empty = all windows.
	 * @param MaxDepth                 Maximum depth (default 30).
	 * @param bIncludeSourceLocations  Include [src=File:Line] tags showing where each widget was created in C++. */
	UFUNCTION(BlueprintCallable, Category = "SlateInspector")
	static FString Snapshot(const FString& Ref, int32 MaxDepth = 30, bool bIncludeSourceLocations = false);

	/** Screenshot a Slate widget or the active editor window. Prefer this over
	 * SceneTools.take_screenshot for Editor UI; use SceneTools only for 3D viewport.
	 * @param Ref  Slate widget ref (from most recent Snapshot). Empty = active window. */
	UFUNCTION(BlueprintCallable, Category = "SlateInspector")
	static FToolsetImage Screenshot(const FString& Ref);

	// -- Action tools (all refs must come from the most recent Snapshot) --

	/** Click a Slate widget identified by its snapshot ref.
	 * Refs reset each Snapshot -- never reuse old refs.
	 * @param Ref         Slate widget ref from the most recent Snapshot.
	 * @param Button      "left", "right", or "middle".
	 * @param DoubleClick True for double-click. */
	UFUNCTION(BlueprintCallable, Category = "SlateInspector")
	static bool Click(const FString& Ref, const FString& Button = TEXT("left"), bool DoubleClick = false);

	/** Hover over a Slate widget, triggering any hover state or tooltip.
	 * Refs reset each Snapshot -- never reuse old refs.
	 * @param Ref  Slate widget ref from the most recent Snapshot. */
	UFUNCTION(BlueprintCallable, Category = "SlateInspector")
	static bool Hover(const FString& Ref);

	/** Type text into a Slate text input widget. Focuses the widget first,
	 * then sends one key event per character.
	 * Refs reset each Snapshot -- never reuse old refs.
	 * @param Ref    Slate textbox ref from the most recent Snapshot.
	 * @param Text   Text to type.
	 * @param Submit Press Enter after typing. */
	UFUNCTION(BlueprintCallable, Category = "SlateInspector")
	static bool Type(const FString& Ref, const FString& Text, bool Submit = false);

	/** Press and release a keyboard key on the currently focused Slate widget.
	 * @param Key  Key name, e.g. "Enter", "Escape", "Tab", "ArrowLeft". */
	UFUNCTION(BlueprintCallable, Category = "SlateInspector")
	static bool PressKey(const FString& Key);

	/** Select an option in a Slate combobox by its text label.
	 * Opens the dropdown, finds the matching text, and clicks it.
	 * Refs reset each Snapshot -- never reuse old refs.
	 * @param Ref    Slate combobox ref from the most recent Snapshot.
	 * @param Value  Exact option text to select. */
	UFUNCTION(BlueprintCallable, Category = "SlateInspector")
	static bool SelectOption(const FString& Ref, const FString& Value);

	/** Drag from one Slate widget to another (mouse down, move, release).
	 * Refs reset each Snapshot -- never reuse old refs.
	 * @param StartRef  Slate widget ref for the drag source.
	 * @param EndRef    Slate widget ref for the drop target. */
	UFUNCTION(BlueprintCallable, Category = "SlateInspector")
	static bool Drag(const FString& StartRef, const FString& EndRef);

	/** List, select, or close top-level Slate editor windows.
	 * @param Action  "list" returns JSON array, "select" brings to front, "close" destroys.
	 * @param Index   Window index for select/close. */
	UFUNCTION(BlueprintCallable, Category = "SlateInspector")
	static FString Windows(const FString& Action = TEXT("list"), int32 Index = -1);

	/** Check if text is present or absent in the Slate widget tree.
	 * Non-blocking: checks once and returns immediately. Poll to wait.
	 * @param Text       Text that must be present (empty = skip).
	 * @param TextGone   Text that must be absent (empty = skip). */
	UFUNCTION(BlueprintCallable, Category = "SlateInspector")
	static bool WaitFor(const FString& Text = TEXT(""), const FString& TextGone = TEXT(""));

	/** Fill multiple Slate form fields at once. Refs from most recent Snapshot only.
	 * @param Fields  Array of {Ref, Value, FieldType} where FieldType is
	 *                "textbox", "checkbox", "combobox", or "slider". */
	UFUNCTION(BlueprintCallable, Category = "SlateInspector")
	static bool FillForm(const TArray<FSlateInspectorFormField>& Fields);

private:

	/** Resolve a ref to a widget, logging a warning if it fails. */
	static TSharedPtr<SWidget> ResolveRefOrWarn(const FString& Ref);

	/** Get the absolute screen-space center of a widget. */
	static FVector2D GetWidgetScreenCenter(TSharedRef<SWidget> Widget);

	/** Map a button name ("left", "right", "middle") to an FKey. */
	static FKey ParseMouseButtonKey(const FString& Button);

	/** Simulate a mouse click at a widget's screen-space center. */
	static bool SimulateClick(TSharedRef<SWidget> Widget, FKey MouseButton, bool bDoubleClick);
};
