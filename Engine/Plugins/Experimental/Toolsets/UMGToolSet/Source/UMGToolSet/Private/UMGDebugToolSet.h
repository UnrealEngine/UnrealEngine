// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Debugging/WidgetLifetimeLogTypes.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "UMGDebugToolSet.generated.h"

/**
 * Debugs UMG at runtime. The widget lifetime log records every user widget constructed,
 * destructed, rebuilt or invalidated while PIE runs, filterable by name, class, event type
 * and player, and the same recording can be opened in the Widget Lifetime Log editor tab.
 * Load this when investigating which widgets are created, rebuilt or torn down in PIE.
 * Widget Blueprint authoring lives in UMGToolSet.
 */
UCLASS(BlueprintType)
class UUMGDebugToolSet : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	// ---- Widget Lifetime Logger ----

	/**
	 * Starts recording Constructed, Destructed and Rebuilt events for every user widget, discarding
	 * events already captured. Query them with GetWidgetLifetimeEvents.
	 *
	 * @param BufferSize            Number of events retained before the oldest are dropped (counted in the status).
	 * @param bCaptureInvalidations Also record Invalidated events for each widget's root Slate widget.
	 *                              Off by default because a HUD invalidates every frame.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|WidgetLogger")
	static void StartWidgetLifetimeLogging(int32 BufferSize = 16384, bool bCaptureInvalidations = false);

	/** Stops recording. Captured events stay queryable until ClearWidgetLifetimeLog or the next start. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|WidgetLogger")
	static void StopWidgetLifetimeLogging();

	/** Discards all captured events. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|WidgetLogger")
	static void ClearWidgetLifetimeLog();

	/** Returns whether recording is running plus how many events are held and were dropped. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "UMG|WidgetLogger")
	static FUMGWidgetLifetimeLogStatus GetWidgetLifetimeLogStatus();

	/**
	 * Returns captured widget lifetime events, newest first.
	 *
	 * @param NameFilter      Case-insensitive substring of the widget name. Empty matches all.
	 * @param ClassFilter     Case-insensitive substring of the widget class name. Empty matches all.
	 * @param EventTypeFilter "Constructed", "Destructed", "Rebuilt" or "Invalidated", any case. Empty matches all.
	 * @param MaxCount        Events to return, newest first. 0 or less returns all.
	 * @param PlayerFilter    Local player index to keep. -1 keeps every player and widgets with no owning player.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "UMG|WidgetLogger")
	static TArray<FUMGWidgetLifetimeEvent> GetWidgetLifetimeEvents(const FString& NameFilter = TEXT(""), const FString& ClassFilter = TEXT(""), const FString& EventTypeFilter = TEXT(""), int32 MaxCount = 100, int32 PlayerFilter = -1);

	/** Opens or focuses the Widget Lifetime Log editor tab, which shows the same recording. Returns false without a Slate UI. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "UMG|WidgetLogger")
	static bool ShowWidgetLifetimeLogWindow();
};
