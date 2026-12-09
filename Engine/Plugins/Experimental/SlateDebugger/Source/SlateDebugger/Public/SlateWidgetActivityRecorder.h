// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Debugging/SlateDebugging.h"
#include "FastUpdate/WidgetUpdateFlags.h"
#include "NavLogTypes.h"
#include "SlateWidgetActivityTypes.h"
#include "Templates/SharedPointer.h"
#include "Widgets/InvalidateWidgetReason.h"

#if WITH_SLATE_DEBUGGING
class FPaintArgs;
class FSlateRect;
class FSlateWindowElementList;
class SWidget;
struct FGeometry;

/**
 * Counts, per widget, the invalidations, paints, prepasses and updates FSlateDebugging reports while it records.
 * Game thread only: events Slate raises on another thread (the loading screen) are ignored.
 */
class FSlateWidgetActivityRecorder
{
public:
	/** Range of FSlateWidgetActivityOptions::MaxWidgets and MaxFrames. */
	static constexpr int32 MinWidgetCap = 64;
	static constexpr int32 MaxWidgetCap = 1048576;
	static constexpr int32 MaxFrameCap = 1000000;

	~FSlateWidgetActivityRecorder();

	/** Discards earlier counts and records with these options, which the caller has validated. */
	void Start(const FSlateWidgetActivityOptions& InOptions);
	void Stop();
	void Clear();
	FSlateWidgetActivityStatus GetStatus() const;
	FSlateWidgetActivityResult Query(const FString& WidgetNameFilter, ESlateWidgetActivitySort SortBy, int32 MinFramesActive, int32 MaxCount, bool bIncludePath) const;

private:
	struct FEntry
	{
		TWeakPtr<const SWidget> Widget;
		FNavLogWidgetRef WidgetRef;
		FNavLogWidgetRef LastInvalidator;
		TWeakPtr<const SWidget> LastInvalidatorWidget;
		const SWidget* LastInvalidatorAddress = nullptr;
		uint64 FirstFrame = 0;
		uint64 LastFrame = 0;
		int32 FramesActive = 0;
		int32 InvalidationCount = 0;
		int32 PaintCount = 0;
		int32 PrepassCount = 0;
		int32 UpdateCount = 0;
		EInvalidateWidgetReason InvalidationReasons = EInvalidateWidgetReason::None;
		ESlateDebuggingInvalidateRootReason InvalidationRootReasons = ESlateDebuggingInvalidateRootReason::None;
		EWidgetUpdateFlags UpdateFlags = EWidgetUpdateFlags::None;
		bool bProjectContent = false;
	};

	FEntry* FindOrAddEntry(const SWidget& Widget);
	int32 GetWholeFramesActive(const FEntry& Entry) const;
	void ResetCounts();

	void HandleWidgetInvalidate(const FSlateDebuggingInvalidateArgs& Args);
	void HandleBeginWidgetPaint(const SWidget* Widget, const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& CullingRect, const FSlateWindowElementList& DrawElements, int32 LayerId);
	void HandleBeginWidgetPrepass(const SWidget* Widget);
	void HandleWidgetUpdated(const FSlateDebuggingWidgetUpdatedEventArgs& Args);
	void HandleEndFrame();

	FSlateWidgetActivityOptions Options;
	// A destroyed widget keeps its entry; EntryIndexByWidget then points its reused address at a new one.
	TArray<FEntry> Entries;
	TMap<const SWidget*, int32> EntryIndexByWidget;
	uint64 StartFrame = 0;
	uint64 LastEndedFrame = 0;
	int32 FramesRecorded = 0;
	int64 NumEventsDropped = 0;
	double StartTimeSeconds = 0.0;
	double StopTimeSeconds = 0.0;
	bool bRecording = false;
};
#endif // WITH_SLATE_DEBUGGING
