// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EditorSubsystem.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "UObject/WeakFieldPtr.h"
#include "EditorAccessibilityGuideSubsystem.generated.h"

class FAccessibilityGuideInputProcessor;
class UAsyncFunctionResultString;
struct FGuideSearch;
class SMenuAnchor;
class SWidget;
class SWindow;
struct FSlateEndWindowPaintArgs;

/** Result returned by HighlightEditorWidget. */
USTRUCT()
struct FEditorWidgetHighlightResult
{
	GENERATED_BODY()

	/** True when the target widget was validated and outlined. */
	UPROPERTY()
	bool bSuccess = false;

	/** Diagnostic reason when bSuccess is false. */
	UPROPERTY()
	FString ErrorMessage;
};

/** Result returned by OpenEditorMenu and OpenSettingsSection. */
USTRUCT()
struct FEditorMenuOpenResult
{
	GENERATED_BODY()

	/** True when the menu or settings section was opened. */
	UPROPERTY()
	bool bSuccess = false;

	/** Diagnostic reason when bSuccess is false. */
	UPROPERTY()
	FString ErrorMessage;
};

/** Result returned by RevealActorInOutliner. */
USTRUCT()
struct FEditorRevealResult
{
	GENERATED_BODY()

	/** True when the item was found and framed in the Scene Outliner. */
	UPROPERTY()
	bool bSuccess = false;

	/** Diagnostic reason when bSuccess is false. */
	UPROPERTY()
	FString ErrorMessage;

	/** Display label of the matched Outliner item. */
	UPROPERTY()
	FString MatchedLabel;
};

/** Result returned by ScrollPaneToItem. */
USTRUCT()
struct FEditorScrollToItemResult
{
	GENERATED_BODY()

	/** True when the item was found and scrolled into view. */
	UPROPERTY()
	bool bSuccess = false;

	/** Diagnostic reason when bSuccess is false. */
	UPROPERTY()
	FString ErrorMessage;

	/** Widget Finder ref for the matched row/widget, ready for HighlightEditorWidget. */
	UPROPERTY()
	FString MatchedWidgetRef;

	/** Matched label or tag text on the found widget. */
	UPROPERTY()
	FString MatchedText;
};

/** Single menu entry or UI command match returned by SearchEditorMenuItems. */
USTRUCT()
struct FEditorMenuItemMatch
{
	GENERATED_BODY()

	/** Origin of the match ("ToolMenu" or "Command"). */
	UPROPERTY()
	FString Source;

	/** Registered UToolMenu name or input binding context name. */
	UPROPERTY()
	FString MenuName;

	/** Section name within the UToolMenu, if applicable. */
	UPROPERTY()
	FString SectionName;

	/** Entry FName or command FName. */
	UPROPERTY()
	FString EntryName;

	/** User-facing label text. */
	UPROPERTY()
	FString Label;

	/** Tooltip or command description text. */
	UPROPERTY()
	FString ToolTip;

	/** Bound keyboard shortcut text, if any. */
	UPROPERTY()
	FString Shortcut;

	/** True when the ToolMenu entry opens a submenu. */
	UPROPERTY()
	bool bIsSubMenu = false;
};

/** Result returned by SearchEditorMenuItems. */
USTRUCT()
struct FEditorMenuSearchResult
{
	GENERATED_BODY()

	/** True when the search query succeeded. */
	UPROPERTY()
	bool bSuccess = false;

	/** Diagnostic reason when bSuccess is false. */
	UPROPERTY()
	FString ErrorMessage;

	/** Total number of matching entries before MaxResults truncation. */
	UPROPERTY()
	int32 TotalMatches = 0;

	/** Ranked list of matching menu entries and commands. */
	UPROPERTY()
	TArray<FEditorMenuItemMatch> Matches;
};

/** Editor subsystem exposing low-vision Slate guidance tools via ToolsetRegistry. */
UCLASS(MinimalAPI)
class UEditorAccessibilityGuideSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:
	bool UsesInstanceDispatch() const override { return true; }
	UObject* ResolveToolDispatchTarget() const override;
	void Deinitialize() override;

	/** First choice for pointing out a control. Pass a literal label, tooltip, tag, actor label, property name or a menu path like Show > Collision.
	 * Scope: Auto, Visible, Viewport, Outliner, EditorPreferences or ProjectSettings. Opens intermediate menus only. Returns the highlighted ref. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "Editor Accessibility")
	UAsyncFunctionResultString* FindAndHighlight(const FString& Query, const FString& Scope = TEXT("Auto"), float DurationSeconds = 0.0f);

	/** Search registered Unreal Editor menus and UI commands by label, tooltip, name, or menu path to discover where an item lives before opening menus. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "Editor Accessibility")
	FEditorMenuSearchResult SearchEditorMenuItems(const FString& Query, int32 MaxResults = 30);

	/** Programmatically open or close a menu, combo button, or submenu by its Widget Finder ref without moving the mouse cursor. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "Editor Accessibility")
	FEditorMenuOpenResult OpenEditorMenu(const FString& WidgetRef, bool bOpen = true);

	/** Open Editor Preferences or Project Settings directly to a section (e.g. Container="Editor", Category="General", Section="Performance") without filtering out surrounding settings. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "Editor Accessibility")
	FEditorMenuOpenResult OpenSettingsSection(const FString& ContainerName, const FString& CategoryName, const FString& SectionName);

	/** Expand parent folders and scroll the Scene Outliner directly to an actor or folder by label without typing into the search box. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "Editor Accessibility")
	FEditorRevealResult RevealActorInOutliner(const FString& ItemLabel);

	/** Programmatically scroll any SScrollBox or virtualized STableViewBase (Details, ListView, TreeView, TileView, Outliner, etc.) to an item matching ItemText without filtering or moving the mouse cursor, returning a highlightable WidgetRef. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "Editor Accessibility")
	FEditorScrollToItemResult ScrollPaneToItem(const FString& PaneWidgetRef, const FString& ItemText);

	/** Outline one visible Slate widget by its Widget Finder ref for low-vision guidance. Stays active until the user interacts with the editor UI (or until DurationSeconds elapses if > 0). */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "Editor Accessibility")
	FEditorWidgetHighlightResult HighlightEditorWidget(const FString& WidgetRef, float DurationSeconds = 0.0f);

	/** Remove the active accessibility outline. Safe to call repeatedly. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "Editor Accessibility")
	void ClearEditorWidgetHighlight();

private:
	static TSharedPtr<SMenuAnchor> ResolveMenuAnchor(const TSharedRef<SWidget>& Widget);
	void CancelSearch();
	void RemoveOutline();
	TSharedPtr<FGuideSearch> PendingSearch;
	TArray<FEditorMenuItemMatch> MenuIndex;
	double MenuIndexExpiresAt = 0.0;
	uint16 MenuIndexRevision = 0;

	// Last successful property lookup. Validate the destination again before use.
	FName LastContainer;
	FName LastCategory;
	FName LastSection;
	TWeakFieldPtr<FProperty> LastProperty;

	void OnPostTick(float DeltaTime);
	void OnEndWindowPaint(const FSlateEndWindowPaintArgs& Args);

	TWeakPtr<SWidget> Target;
	TWeakPtr<SWindow> TargetWindow;
	double StartedAt = 0;
	double ExpiresAt = 0;
	bool bPendingClearFromInput = false;
	FDelegateHandle TickHandle;
	FDelegateHandle PaintHandle;
	TSharedPtr<FAccessibilityGuideInputProcessor> InputProcessor;

	friend class FAccessibilityGuideInputProcessor;
	friend struct FGuideSearch;
	friend class FEditorAccessibilityGuideTest;
};
