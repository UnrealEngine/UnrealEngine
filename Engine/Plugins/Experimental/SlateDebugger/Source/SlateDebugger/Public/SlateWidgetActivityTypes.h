// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "NavLogTypes.h"
#include "SlateWidgetActivityTypes.generated.h"

/** Which count orders GetWidgetActivity; every order is busiest first. */
UENUM(BlueprintType)
enum class ESlateWidgetActivitySort : uint8
{
	FramesActive,
	Invalidations,
	Paints,
	Prepasses,
	Updates
};

/** What StartWidgetActivityRecording captures. Pass {} for the defaults. */
USTRUCT(BlueprintType)
struct FSlateWidgetActivityOptions
{
	GENERATED_BODY()

	/** Widgets tracked, 64 to 1048576. Events of further widgets only add to NumEventsDropped. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateWidgetActivity")
	int32 MaxWidgets = 16384;

	/** Whole frames to record before recording stops by itself, 0 to 1000000. 0 records until StopWidgetActivityRecording. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateWidgetActivity")
	int32 MaxFrames = 0;

	/** Only widgets inside a game viewport (PIE), skipping editor UI. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateWidgetActivity")
	bool bProjectContentOnly = false;

	/** Count invalidations, with their reasons and the widget that caused them. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateWidgetActivity")
	bool bCaptureInvalidations = true;

	/** Count paints. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateWidgetActivity")
	bool bCapturePaints = true;

	/** Count prepasses, the desired size computations of a layout pass. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateWidgetActivity")
	bool bCapturePrepasses = true;

	/** Count updates: ticks, active timers, repaints and volatile paints. */
	UPROPERTY(BlueprintReadWrite, Category = "SlateWidgetActivity")
	bool bCaptureUpdates = true;
};

/** One widget's activity while recording ran. */
USTRUCT(BlueprintType)
struct FSlateWidgetActivity
{
	GENERATED_BODY()

	/** The widget. For a UMG widget the debug name holds its Widget Blueprint and widget name. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	FNavLogWidgetRef Widget;

	/** Short Slate path to the widget, only with bIncludePath and only while the widget lives. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	FString WidgetPath;

	/** The widget is inside a game viewport rather than editor UI. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	bool bProjectContent = false;

	/** The widget was destroyed before the query; its counts are kept. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	bool bDestroyed = false;

	/** Whole frames with any recorded event for this widget; equal to FramesRecorded when it was active every frame. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	int32 FramesActive = 0;

	/** Engine frame counter of the first recorded event, comparable with a focus record's FrameCounter. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	int64 FirstFrame = 0;

	/** Engine frame counter of the last recorded event. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	int64 LastFrame = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	int32 InvalidationCount = 0;

	/** Every invalidation reason seen, for example "Layout|Paint". */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	FString InvalidationReasons;

	/** Every invalidation root reason seen (ChildOrder, Root, ScreenPosition); set only for invalidation roots. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	FString InvalidationRootReasons;

	/** The widget whose change caused the latest invalidation; empty when the widget invalidated itself. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	FNavLogWidgetRef LastInvalidator;

	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	int32 PaintCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	int32 PrepassCount = 0;

	/** Paints and fast path updates of the widget while it had update flags set. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	int32 UpdateCount = 0;

	/** Every update flag seen, for example "NeedsTick|NeedsVolatilePaint". */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	FString UpdateFlags;
};

USTRUCT(BlueprintType)
struct FSlateWidgetActivityResult
{
	GENERATED_BODY()

	/** Busiest first by SortBy, at most MaxCount. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	TArray<FSlateWidgetActivity> Widgets;

	/** Widgets that matched the filters before MaxCount cut the list. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	int32 NumMatching = 0;

	/** Frames that began after the start or last clear and ended while recording; event counts also cover the partial end frames. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	int32 FramesRecorded = 0;

	/** Events ignored because MaxWidgets widgets were already tracked; non-zero means the list is incomplete, so raise MaxWidgets. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	int64 NumEventsDropped = 0;
};

USTRUCT(BlueprintType)
struct FSlateWidgetActivityStatus
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	bool bRecording = false;

	/** Whole frames recorded, as in FSlateWidgetActivityResult. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	int32 FramesRecorded = 0;

	/** Seconds from the start or the last clear to the stop, or to now while recording. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	double DurationSeconds = 0.0;

	/** Widgets tracked, destroyed ones included. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	int32 NumWidgets = 0;

	/** Events ignored because MaxWidgets widgets were already tracked. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	int64 NumEventsDropped = 0;

	/** The options of the last start. */
	UPROPERTY(BlueprintReadOnly, Category = "SlateWidgetActivity")
	FSlateWidgetActivityOptions Options;
};
