// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "Logging/LogMacros.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "NavLogTypes.h"
#include "NavigationLoggerToolSet.generated.h"

NAVIGATIONLOGGERTOOLSET_API DECLARE_LOG_CATEGORY_EXTERN(LogSlateNav, Log, All);

/** AI toolset for querying recorded Slate/CommonUI focus & navigation events. */
UCLASS(BlueprintType)
class UNavigationLoggerToolSet : public UToolsetDefinition
{
	GENERATED_BODY()
public:
	/** Begin recording Slate/CommonUI focus & navigation events into an in-memory buffer.
	 *  @param bCaptureCallstack Capture a C++ callstack on each FocusReceived (heavier).
	 *  @param bCaptureCommonUIIntent Attach CommonUI active-root/input-mode intent to focus records.
	 *  @param BufferSize Ring buffer capacity (oldest events drop when full). */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "SlateNav|Control")
	static void StartFocusRecording(bool bCaptureCallstack = true, bool bCaptureCommonUIIntent = true, int32 BufferSize = 16384);

	/** Stop recording; the buffer is retained for querying. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "SlateNav|Control")
	static void StopFocusRecording();

	/** Clear all recorded events. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "SlateNav|Control")
	static void ClearFocusLog();

	/** Recording status: on/off, record count, dropped count, time span. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SlateNav|Query")
	static FNavLogStatus GetFocusLogStatus();

	/** Recent events (newest first), filtered.
	 *  @param WidgetNameFilter Case-insensitive substring matched against any widget in a record. Empty = all.
	 *  @param EventTypeFilter One of Input/AttemptNavigation/ExecuteNavigation/FocusChanging/FocusReceived/FocusLost. Empty = all.
	 *  @param FocusCauseFilter One of Mouse/Navigation/SetDirectly/Cleared/OtherWidgetLostFocus/WindowActivate. Empty = all; excludes non-focus records when set.
	 *  @param UserIndex -1 = all users.
	 *  @param MaxCount Maximum records to return.
	 *  @param bIncludePath false = omit the widget path (leaf + cause + intent only) for cheap bulk browsing. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SlateNav|Query")
	static TArray<FNavLogRecord> GetFocusEvents(const FString& WidgetNameFilter, const FString& EventTypeFilter, const FString& FocusCauseFilter = TEXT(""), int32 UserIndex = -1, int32 MaxCount = 50, bool bIncludePath = true);

	/** Reconstruct the causal chain (input -> navigation -> focus + intent + callstack) that gave a widget focus.
	 *  @param WidgetName Case-insensitive substring identifying the widget that received focus.
	 *  @param OccurrenceFromEnd 0 = most recent time it received focus, 1 = the time before, etc. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SlateNav|Query")
	static FFocusPathResult ReconstructFocusPath(const FString& WidgetName, int32 OccurrenceFromEnd = 0);

	/** What has focus RIGHT NOW for a user, queried live from Slate, with its full widget path.
	 *  @param UserIndex -1 = the keyboard user. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SlateNav|Query")
	static FNavLogRecord GetCurrentFocus(int32 UserIndex = -1);

	/** Lightweight chronological digest of recorded events (oldest->newest). No paths/callstack.
	 *  @param MaxCount Maximum entries (most recent), returned oldest-first.
	 *  @param EventTypeFilter One of Input/AttemptNavigation/ExecuteNavigation/FocusChanging/FocusReceived/FocusLost. Empty = all.
	 *  @param FocusCauseFilter One of Mouse/Navigation/SetDirectly/Cleared/OtherWidgetLostFocus/WindowActivate. Empty = all; excludes non-focus records when set.
	 *  @param UserIndex -1 = all users. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SlateNav|Query")
	static TArray<FNavLogTimelineEntry> GetFocusTimeline(int32 MaxCount = 200, const FString& EventTypeFilter = TEXT(""), const FString& FocusCauseFilter = TEXT(""), int32 UserIndex = -1);

	/** The full causal chain for ONE event, located precisely by its sequence number (from any
	 *  GetFocusEvents/GetFocusTimeline row). FocusReceived -> full path + symbolicated callstack +
	 *  intent + linked input/nav; other event types -> that record bare. bFound=false if evicted.
	 *  @param Seq The record's sequence number. */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "SlateNav|Query")
	static FFocusPathResult GetFocusEventDetail(int64 Seq);

	//~ Begin UToolsetDefinition Interface
	virtual bool IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End UToolsetDefinition Interface
};
