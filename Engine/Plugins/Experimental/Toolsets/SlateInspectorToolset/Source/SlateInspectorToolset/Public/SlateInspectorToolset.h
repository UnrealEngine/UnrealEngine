// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"
#include "Input/Events.h"
#include "SlateInspectorToolsetTypes.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "ToolsetRegistry/ToolsetImage.h"
#include "ToolsetRegistry/ToolsetPermissionProvider.h"
#include "Widgets/SWidget.h"

#include "SlateInspectorToolset.generated.h"

class FSubsystemCollectionBase;

/** One enclosing UUserWidget in a resolved widget's outer chain. */
USTRUCT(BlueprintType)
struct FSlateInspectorToolsetUMGOuter
{
	GENERATED_BODY()

	/** UUserWidget object name. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateInspectorToolset")
	FString Name;

	/** UUserWidget class name. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateInspectorToolset")
	FString Class;
};

/**
 * Result of GetUMGInfo: the UMG UWidget behind a Slate ref, plus a live handle.
 *
 * The toolset registry serializes Widget as a {"refPath": "..."} handle, which
 * the agent can pass to ObjectTools.list_properties / get_properties /
 * set_properties to read or write the widget's reflected UPROPERTYs.
 */
USTRUCT(BlueprintType)
struct FSlateInspectorToolsetUMGInfoResult
{
	GENERATED_BODY()

	/** Error message when resolution failed; empty on success. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateInspectorToolset")
	FString Error;

	/** The live UI-tech object wrapping the Slate widget (a UMG UWidget in practice).
	 *  Non-null exactly when Error is empty. Serialized as a {refPath} handle for use
	 *  with ObjectTools property accessors, which reflect over the instance's own class. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateInspectorToolset")
	TObjectPtr<UObject> Widget = nullptr;

	/** UWidget name in its hierarchy, e.g. "SaveButton". */
	UPROPERTY(BlueprintReadOnly, Category = "SlateInspectorToolset")
	FString WidgetName;

	/** UWidget class name, e.g. "Button". */
	UPROPERTY(BlueprintReadOnly, Category = "SlateInspectorToolset")
	FString WidgetClass;

	/** Owning WidgetBlueprint asset path; empty when unknown. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateInspectorToolset")
	FString Asset;

	/** "self" when the widget itself carried UMG metadata, "parent" when an ancestor did. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateInspectorToolset")
	FString ResolvedVia;

	/** Enclosing UUserWidget chain, innermost first. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateInspectorToolset")
	TArray<FSlateInspectorToolsetUMGOuter> OuterUserWidgets;
};

/** Describes a single form field for the FillForm tool. */
USTRUCT(BlueprintType)
struct FSlateInspectorToolsetFormField
{
	GENERATED_BODY()

	/** The ref identifier of the form field widget. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	FString Ref;

	/** The value to set. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	FString Value;

	/** The type of field: "textbox", "checkbox", or "combobox". */
	UPROPERTY(BlueprintReadWrite, Category = "SlateInspectorToolset")
	FString FieldType;
};

/**
 * Slate UI automation toolset.
 *
 * Exposes snapshot, screenshot, and interaction tools for driving the
 * Unreal Editor UI programmatically.  Registered via UToolsetRegistry
 * so the ModelContextProtocol plugin picks them up automatically.
 *
 * A shallow root observer (depth 0) continuously tracks top-level
 * windows.  Before working with a specific window or panel, call
 * Observe() on it to get deep widget coverage, then Unobserve() when
 * done.  Observers walk their subtree every ~100ms, assigning refs to
 * newly appeared widgets and keeping the ref cache current.
 *
 * Input simulation uses direct Slate event APIs (ProcessKeyCharEvent,
 * ProcessMouseButtonDownEvent, etc.).
 */
UCLASS(BlueprintType, MinimalAPI)
class USlateInspectorToolset : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:

	SLATEINSPECTORTOOLSET_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	SLATEINSPECTORTOOLSET_API virtual void Deinitialize() override;

	/** Register or unregister the toolset at runtime. */
	void SetToolsetEnabled(bool bEnabled);

	/** Capture a Slate UI accessibility snapshot.  Use this to read the current
	 * widget tree and discover refs for action tools (Click, Type, Hover, etc.).
	 * A shallow root observer (depth 0) covers top-level windows automatically.
	 * Before interacting with a specific window or panel, call Observe() on it
	 * to get deep coverage, then Snapshot that subtree to see its contents.
	 * Refs discovered by a previous Snapshot remain usable. You do NOT need to
	 * call Snapshot again before every action.
	 * @param Ref                      Subtree root ref. Empty = all windows.
	 * @param MaxDepth                 Maximum depth (default 30).
	 * @param bIncludeSourceLocations  Include [src=File:Line] tags showing where each widget was created in C++. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API FString Snapshot(const FString& Ref, int32 MaxDepth = 30, bool bIncludeSourceLocations = false);

	/** Resolve a Slate widget ref back to the UMG UWidget that created it (for UMG
	 * and PIE UIs). Returns the UWidget name, its UClass, the owning WidgetBlueprint
	 * asset path, the enclosing UUserWidget chain, and a live Widget handle.
	 * "resolvedVia" is "self" when the widget itself carries UMG metadata, or
	 * "parent" when an ancestor did.
	 * On failure Error is set and Widget is null: either the widget is pure Slate
	 * with no UMG owner, or its authoring UWidget has since been destroyed. The
	 * remaining metadata fields are still filled in for the latter case.
	 * @param Ref  Slate widget ref from Snapshot. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API FSlateInspectorToolsetUMGInfoResult GetUMGInfo(const FString& Ref);

	/** Register an observer on a widget subtree so its refs are continuously
	 * kept up to date (~100ms tick).  Call this on the window or panel you are
	 * about to work with. It ensures new widgets appearing in that subtree
	 * are assigned refs automatically.  Unobserve when you are done.
	 * A shallow root observer (depth 0) already covers top-level windows.
	 * @param Ref       Root widget ref to observe. Empty = all visible windows.
	 * @param MaxDepth  Maximum depth to walk from the root. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API FString Observe(const FString& Ref, int32 MaxDepth = 30);

	/** Remove an observer by its identifier.
	 * @param Identifier  The identifier returned by Observe(). */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API bool Unobserve(const FString& Identifier);

	/** List all active observers as a JSON array for debugging.
	 * Each entry includes the observer identifier, whether it is the root observer,
	 * the root widget ref (if any), max depth, and cached snapshot size. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API FString ListObservers();

	/** Screenshot a Slate widget or an editor window. Prefer this over
	 * SceneTools.take_screenshot for Editor UI; use SceneTools only for 3D viewport.
	 * Pass a window ref from Windows("list") to capture a specific window; with no ref
	 * it captures the active window, falling back to the main editor window when nothing
	 * is active. An empty image means the capture failed; the log names the reason.
	 * @param Ref  Slate widget or window ref. Empty = active window, else main window. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API FToolsetImage Screenshot(const FString& Ref);

	// -- Action tools --

	/** Click a Slate widget identified by its ref.
	 * Returns false without clicking when the target point would not receive the event --
	 * something is on top of it, or the widget has no arranged size. The log and LastRefusal()
	 * name the reason. True means the event was delivered to the widget's branch, not that the
	 * widget handled it.
	 * @param Ref     Slate widget ref.
	 * @param Params  Button, double-click, modifiers and position; omitted fields keep their defaults. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Execute"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API bool Click(const FString& Ref, const FSlateInspectorToolsetClickParams& Params = FSlateInspectorToolsetClickParams());

	/** Hover over a Slate widget, triggering any hover state or tooltip.
	 * Returns false without hovering when the target point is covered or the widget is unarranged.
	 * Unlike the other action tools, Hover moves the OS cursor, since hover state only lasts while
	 * the pointer stays over the widget. On Mac, Click, Drag and Scroll move it too and leave it
	 * on the target, because Mac only routes pointer input to the window under the real cursor.
	 * @param Ref     Slate widget ref.
	 * @param Params  Position to hover; omitted fields keep their defaults. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API bool Hover(const FString& Ref, const FSlateInspectorToolsetHoverParams& Params = FSlateInspectorToolsetHoverParams());

	/** Report whether a widget is reachable by pointer input, without changing anything.
	 * Returns JSON {reached, samples, reachedSamples, x, y, reason}, using the same hit test Click,
	 * Hover, Drag and Scroll refuse on; `reason` names the obstruction.
	 * Grid > 1 samples a Grid x Grid lattice inset inside the widget instead of a single point.
	 * `reachedSamples` counts the samples that hit, and x/y locate the first sample that missed.
	 * @param Ref     Slate widget ref.
	 * @param Params  Position and grid size; omitted fields keep their defaults. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API FString HitTest(const FString& Ref, const FSlateInspectorToolsetHitTestParams& Params = FSlateInspectorToolsetHitTestParams());

	/** Scroll the mouse wheel over a Slate widget.
	 * Hit-tested like Click; returns false without scrolling if the point is covered or unarranged.
	 * @param Ref     Slate widget ref to scroll over. The event routes to whatever is under that
	 *                point handles scrolling, which is usually an ancestor of the ref.
	 * @param Params  Ticks, modifiers and position; omitted fields keep their defaults. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Execute"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API bool Scroll(const FString& Ref, const FSlateInspectorToolsetScrollParams& Params = FSlateInspectorToolsetScrollParams());

	/** Why the last action tool refused, as JSON {seq, tool, target, reason}; seq is 0 when nothing
	 * has refused this session. seq increments on each refusal, so sample it before an action and
	 * compare afterwards to tell a new refusal from one already read.
	 * Only Click, Hover, Scroll, Drag, Type, Focus and SelectOption record refusals, and they record
	 * one every time they return false unless Slate is not running. Read-only tools such as Snapshot
	 * and HitTest never change it. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API FString LastRefusal();

	/** Type text into a Slate text input widget. Focuses the widget first,
	 * then sends one key event per character.
	 * @param Ref    Slate textbox ref.
	 * @param Text   Text to type.
	 * @param Submit Press Enter after typing. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Execute"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API bool Type(const FString& Ref, const FString& Text, bool Submit = false);

	/** Press and release a key on the currently focused Slate widget.
	 * Supports modifier prefixes: "Ctrl+C", "Shift+1". Gamepad keys (e.g.
	 * "Gamepad_FaceButton_Bottom", "Gamepad_DPad_Down") are routed as controller
	 * input so focus-based menus (CommonUI) respond as they would to hardware.
	 * Returns false without sending anything when the key name is unknown, or,
	 * for gamepad keys, when no Slate user is mapped to the default input device.
	 * @param Key  Key name with optional modifiers, e.g. "Enter", "Ctrl+A", "Gamepad_DPad_Up". */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Execute"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API bool PressKey(const FString& Key);

	/** Set Slate keyboard/navigation focus to a widget. Useful before gamepad
	 * navigation in PIE when the game has not set an initial focus target.
	 * @param Ref        Slate widget ref.
	 * @param UserIndex  Slate user index (0 = primary player). */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API bool Focus(const FString& Ref, int32 UserIndex = 0);

	/** Select an option in a Slate combobox by its text label.
	 * Opens the dropdown, finds the matching text, and clicks it.
	 * @param Ref    Slate combobox ref.
	 * @param Value  Exact option text to select. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Execute"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API bool SelectOption(const FString& Ref, const FString& Value);

	/** Drag from one Slate widget to another (mouse down, stepped move, release).
	 * Both ends are hit-tested first; returns false without dragging if either is covered
	 * or unarranged.
	 * The pointer is stepped along the path, so drag detection fires partway and the target
	 * receives OnDragOver, including once at the drop point.
	 * Start and end positions are normalized within each widget and default to the center. Use them to
	 * aim at edge-band drop zones, e.g. EndPosition.Y = 0.1 to drop against the target's top edge.
	 * Leave EndRef empty and pass MoveBy to drag StartRef by a distance instead of onto another
	 * widget, e.g. splitters, sliders, scrollbars and divider grips. EndPosition is then ignored,
	 * and a zero MoveBy is refused since the drag would not move.
	 * @param StartRef  Slate widget ref for the drag source.
	 * @param EndRef    Slate widget ref for the drop target; empty means "drag StartRef itself".
	 * @param Params    Modifiers, start/end positions and MoveBy; omitted fields keep their defaults. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Execute"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API bool Drag(const FString& StartRef, const FString& EndRef,
		const FSlateInspectorToolsetDragParams& Params = FSlateInspectorToolsetDragParams());

	/** List, select, close or resize top-level Slate editor windows.
	 * "list" returns a JSON array of {index, ref, title, active, regular, x, y, width, height}.
	 * Pass the ref to Screenshot or Snapshot to target that window; the index is positional
	 * and changes as windows open and close, the ref does not.
	 * "resize" and "maximize" also work under -RenderOffScreen.
	 * @param Action  "list" returns JSON array, "select" brings to front, "close" destroys,
	 *                "resize" applies Width/Height, "maximize" fills the primary work area.
	 * @param Index   Window index for select/close/resize/maximize. Ignored when Ref is given.
	 * @param Width   New width in screen pixels, for "resize".
	 * @param Height  New height in screen pixels, for "resize".
	 * @param Ref     Window ref from "list"; takes precedence over Index. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API FString Windows(const FString& Action = TEXT("list"), int32 Index = -1,
		int32 Width = 0, int32 Height = 0, const FString& Ref = TEXT(""));

	/** Check if text is present or absent in the Slate widget tree.
	 * Non-blocking: checks once and returns immediately. Poll to wait.
	 * @param Text       Text that must be present (empty = skip).
	 * @param TextGone   Text that must be absent (empty = skip). */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API bool WaitFor(const FString& Text = TEXT(""), const FString& TextGone = TEXT(""));

	/** Fill multiple Slate form fields at once.
	 * @param Fields  Array of {Ref, Value, FieldType} where FieldType is
	 *                "textbox", "checkbox", or "combobox". */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Execute"), Category = "SlateInspectorToolset")
	static SLATEINSPECTORTOOLSET_API bool FillForm(const TArray<FSlateInspectorToolsetFormField>& Fields);

	//~ Begin IToolsetProvider Interface
	virtual bool IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End IToolsetProvider Interface

private:

	/** Forwarded from FSlateApplication::OnPostTick to drive observer updates. */
	void OnSlatePostTick(float DeltaTime);

	/** Purges refs to widgets destroyed when a PIE session ends, so stale refs fail fast. */
	void OnEndPIE(bool bIsSimulating);

	/** Resolve a ref to a widget, logging a warning if it fails. */
	static TSharedPtr<SWidget> ResolveRefOrWarn(const FString& Ref);

	/** Resolve a ref for an action tool, recording a refusal for LastRefusal() if it fails. */
	static TSharedPtr<SWidget> ResolveRefOrRefuse(const FString& Tool, const FString& Ref);

	/** Log a refusal and store it for LastRefusal(). */
	static void RecordRefusal(const FString& Tool, const FString& Target, const FString& Reason);

	/** Map a button name ("left", "right", "middle") to an FKey. */
	static FKey ParseMouseButtonKey(const FString& Button);

	/**
	 * Simulate a mouse click at a normalized point inside a widget; (0.5, 0.5) is its center.
	 * @param Tool    Tool name recorded if the click is refused, e.g. "click" or "select".
	 * @param Target  Ref recorded as the target if the click is refused.
	 */
	static bool SimulateClick(const FString& Tool, const FString& Target, TSharedRef<SWidget> Widget, FKey MouseButton, bool bDoubleClick,
		const FModifierKeysState& ModifierKeys = FModifierKeysState(),
		const FSlateInspectorToolsetNormalizedPoint& Position = FSlateInspectorToolsetNormalizedPoint());

	bool bToolsetRegistered = false;

	FDelegateHandle PostTickDelegateHandle;

	FDelegateHandle EndPIEDelegateHandle;

	FString RootObserverIdentifier;
};
