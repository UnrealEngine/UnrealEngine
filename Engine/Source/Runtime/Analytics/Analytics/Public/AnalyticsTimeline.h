// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Misc/DateTime.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "ProfilingDebugging/MiscTrace.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

/**
 * Handle to a span. Used to access the span handle from the system.
 */
struct FAnalyticsTimelineSpanHandle
{
	FGuid Id;

	bool IsValid() const
	{
		return Id.IsValid();
	}

	bool operator==(const FAnalyticsTimelineSpanHandle& Other) const
	{
		return Id == Other.Id;
	}

	bool operator!=(const FAnalyticsTimelineSpanHandle& Other) const
	{
		return Id != Other.Id;
	}
};

/**
 * Whether a span is our own work or a wait on something outside our control.
 */
enum class EAnalyticsTimelineSpanKind : uint8
{
	Work,
	ExternalBlocking,
	Num
};

/**
 * A recorded span. Times are seconds relative to the timeline origin; EndSeconds < 0 means open.
 */
struct FAnalyticsTimelineSpan
{
	/**
	 * Unique within the timeline, and across timelines.
	 */
	FGuid Id;

	/**
	 * The name of the span. Used to identify semantically.
	 */
	FName Name;

	/**
	 * Distance from the root.
	 */
	int32 Depth = 0;

	double StartSeconds = 0.0;
	double EndSeconds = -1.0;

	EAnalyticsTimelineSpanKind Kind = EAnalyticsTimelineSpanKind::Work;

	/**
	 * Free-form key/value details. Writable after the span closes.
	 */
	TMap<FName, FString> Annotations;

	/**
	 * Whether the span has been ended, or not.
	 * @return True if the span is still open (either actively, or a child is open), false if it is completed.
	 */
	bool IsOpen() const
	{
		return EndSeconds < 0.0;
	}

	/**
	 * Whether the span is currently open and performing active time or not.
	 * @return True if the span is currently active, false if there is a child span still open.
	 */
	bool IsActive() const
	{
		return IsOpen() && !bChildOpen;
	}

private:
	// Bookkeeping the timeline maintains.
	friend class FAnalyticsTimeline;

	/**
	 * The child's reference to the parent.
	 */
	int32 ParentIndex = INDEX_NONE;

	/**
	 * Accumulator for own-work time, excluding the live stretch.
	 * Use GetExclusiveSeconds to include live.
	 */
	double ExclusiveAccruedSeconds = 0.0;

	/**
	 * When this span last resumed its own work.
	 */
	double LastResumeSeconds = 0.0;

	/**
	 * Whether a child is open. Begin moves the cursor onto the new span, so a span never has two at once.
	 */
	bool bChildOpen = false;

#if MISCTRACE_ENABLED
	uint64 TraceRegionId = 0;
#endif
};

/**
 * Primary interface for controlling a single sequential span timeline. FAnalyticsTimeline maintains a persistent record of the spans, even upon completions. 
 * This makes FAnalyticsTimeline ideal for measuring phases & time slices with the purpose of tracking times, and generating analytics for subsequent telemetry emission.
 *
 * The topology of spans should be considered as such:
 * Nested - one child per generation:
 * Parent P1
 * -> Child Span C1
 *	-> Sub Child Span SC1
 *
 * Sequential - siblings chained under one parent:
 * Parent P1
 * -> Child Span C1
 *	-> Sub Child Span SC1
 *	- Child Span C1 Ended
 * -> Child Span C2
 *	-> Sub Child Span SC2
 *	- Child Span C2 Ended
 *
 * Both are stored the same way: creation order, which for a single line of execution is depth-first order.
 * 
 * @remarks This class is not thread safe, and doesn't support forking. To track forks, wrap an entire thread/async work with a span from the main thread, concluding the span at it's join point. 
 */
class FAnalyticsTimeline
{
public:
	/** Stamps the time origin and clears any previous recording. */
	ANALYTICS_API void Start();
	ANALYTICS_API void Reset();

	bool IsStarted() const
	{
		return bStarted;
	}

	/**
	 * Opens a child of the current span. The newly created span is now the current span.
	 * @param Name The name of the span.
	 * @param Kind The kind of span. EAnalyticsTimelineSpanKind::Work by default; EAnalyticsTimelineSpanKind::ExternalBlocking to annotate an operation we don't control (e.g. user input).
	 * @return The handle to the underlying span.
	 */
	ANALYTICS_API FAnalyticsTimelineSpanHandle Begin(FName Name, EAnalyticsTimelineSpanKind Kind = EAnalyticsTimelineSpanKind::Work);

	/**
	 * Ends a span, and force closes everything still open below it.
	 * @param Handle The span handle to end.
	 */
	ANALYTICS_API void End(FAnalyticsTimelineSpanHandle Handle);

	/**
	 * Ends a span by name, and force closes everything still open below it.
	 * @param Name The name of the event to attempt to end.
	 */
	ANALYTICS_API void End(FName Name);

	/**
	 * Closes every open span. Use on cancel paths.
	 */
	ANALYTICS_API void EndAll();

	/**
	 * Adds an annotation to a specific span.
	 * @param Handle The handle to add annotations to.
	 * @param Key The identity of the annotation.
	 * @param Value The annotation.
	 */
	ANALYTICS_API void Annotate(FAnalyticsTimelineSpanHandle Handle, FName Key, FString Value);

	/** 
	 * Every span, in depth-first order.
	 */
	const TArray<FAnalyticsTimelineSpan>& GetSpans() const
	{
		return Spans;
	}

	/**
	 * Gets the span representation of the requested handle.
	 * @param Handle The handle to search for.
	 * @return The span if it exists given the handle, default otherwise.
	 */
	ANALYTICS_API TOptional<FAnalyticsTimelineSpan> Find(FAnalyticsTimelineSpanHandle Handle) const;

	/**
	 * Gets the handle of the currently active span.
	 * @return The currently active handle. Invalid if there are no active spans.
	 */
	ANALYTICS_API FAnalyticsTimelineSpanHandle GetCurrent() const;

	/**
	 * Gets the handle of the parent for the provided handle.
	 * @param Handle The handle of which to obtain the parent of.
	 * @return The parent handle if it exists. Invalid if there is no parent (this is currently a root node).
	 */
	ANALYTICS_API FAnalyticsTimelineSpanHandle GetParent(FAnalyticsTimelineSpanHandle Handle) const;

	/**
	 * Gets all the direct children of the associated handle.
	 * @param Handle The handle to get the children of.
	 * @param OutChildren Out array to place children in.
	 */
	ANALYTICS_API void GetChildren(FAnalyticsTimelineSpanHandle Handle, TArray<FAnalyticsTimelineSpanHandle>& OutChildren) const;

	/**
	 * Gets all the descendants of the associated handle, in depth-first order.
	 * @param Handle The handle to get the descendants of.
	 * @param OutDescendants Out array to place descendants in.
	 */
	ANALYTICS_API void GetDescendants(FAnalyticsTimelineSpanHandle Handle, TArray<FAnalyticsTimelineSpanHandle>& OutDescendants) const;

	/**
	 * The span the recording opened with, or invalid when nothing was recorded.
	 * @return The root of the main line of execution.
	 */
	ANALYTICS_API FAnalyticsTimelineSpanHandle GetRoot() const;

	/**
	 * Walks up the parent chain. O(depth).
	 * @param Handle the handle to check to see if it's a descendant of the target.
	 * @param Ancestor the ancestor to check against.
	 * @return True if Handle was a descendant of Ancestor.
	 */
	ANALYTICS_API bool IsDescendantOf(FAnalyticsTimelineSpanHandle Handle, FAnalyticsTimelineSpanHandle Ancestor) const;

	/**
	 * Wall time from open to close. Open spans report time so far.
	 * @param Handle The handle to get the total seconds for.
	 * @return The total seconds the handle was open.
	 */
	ANALYTICS_API double GetTotalSeconds(FAnalyticsTimelineSpanHandle Handle) const;

	/**
	 * True when the span is open and no child is running: it is doing its own work now. It is accruing exclusive time.
	 * @param Handle The handle to check if currently active.
	 */
	ANALYTICS_API bool IsSelfActive(FAnalyticsTimelineSpanHandle Handle) const;

	/**
	 * Own work: time not spent blocked in a child. O(1), a running accumulator banked on suspend and resume. Open
	 * spans include time since the last resume.
	 *
	 * @param Handle The handle to get the exclusive seconds of.
	 */
	ANALYTICS_API double GetExclusiveSeconds(FAnalyticsTimelineSpanHandle Handle) const;

	/**
	 * Total time spent in ExternalBlocking spans at or below this one. A wait nested inside another is already part of the outer one, so it is not counted twice.
	 * @param Handle The handle to get the external blocking seconds of.
	 * @returns The total external blocking time of all span, and it's entire subtree.
	 */
	ANALYTICS_API double GetExternalBlockingSeconds(FAnalyticsTimelineSpanHandle Handle) const;

	/**
	 * Total minus external blocking. The part we are actually answerable for.
	 * @param Handle The handle to obtain attributable seconds of.
	 * @return The duration of time that active work occurred (either by the span, or it's subtree).
	 */
	ANALYTICS_API double GetAttributableSeconds(FAnalyticsTimelineSpanHandle Handle) const;

	FDateTime GetStartUtc() const
	{
		return StartUtc;
	}

	/**
	 * Indented dump: name, total, exclusive, blocking.
	 * @return A string representation of the timeline.
	 */
	ANALYTICS_API FString ToString() const;

	/** Signature of the clock the timeline reads. Must return monotonically non-decreasing seconds. */
	using FClockFunction = TFunction<double()>;

	/**
	 * Replaces the clock the timeline reads.
	 * Pass nullptr to return to FPlatformTime::Seconds.
	 * Lets callers drive the timeline from a recorded or simulated time source
	 * @param InClock The clock to read, or nullptr for the platform clock.
	 * @remarks Set this before FAnalyticsTimeline::Start, as it's used throughout a session.
	 */
	ANALYTICS_API void SetClockFunction(FClockFunction InClock);

private:
	double ReadClock() const;
	double Now() const;
	double GetEndOrNow(const FAnalyticsTimelineSpan& Span) const;

	const FAnalyticsTimelineSpan* FindRef(FAnalyticsTimelineSpanHandle Handle) const;

	/**
	 * Resolves a handle to a position in Spans, or INDEX_NONE.
	 * @param Handle The handle to find the index of.
	 * @return The index of the handle.
	 */
	int32 FindIndex(FAnalyticsTimelineSpanHandle Handle) const;

	/**
	 * Last index belonging to the subtree rooted at Index.
	 * @param Index The resolved index of the span to determine the subtree end.
	 */
	int32 FindSubtreeEnd(int32 Index) const;

	/** 
	 * Mints the next span id from the session guid.
	 * @return The span id.
	 */
	FGuid MakeSpanId();

	/**
	 * Ends the span at a resolved index.
	 */
	void EndAt(int32 Index);

	/**
	 * Ends the entire subtree at a given index.
	 * @param Index The index to end the entire subtree of.
	 */
	void EndSubtreeAt(int32 Index);

	/** Depth-first order, which for one line of execution is just creation order. */
	TArray<FAnalyticsTimelineSpan> Spans;

	TMap<FGuid, int32> IdToIndex;

	int32 CurrentIndex = INDEX_NONE;
	double OriginSeconds = 0.0;
	FDateTime StartUtc = FDateTime(0);
	bool bStarted = false;

	/** 
	 * Stamped once per Start. Span ids are this plus a serial, so they stay unique across timelines.
	 */
	FGuid SessionId;
	uint32 NextSpanSerial = 0;

	/**
	 * Unset means the platform clock. Survives Reset so an injected clock does not have to be reinstalled.
	 */
	FClockFunction ClockFunction;
};

/**
 * RAII helper for synchronous scopes. Async work must use explicit handles.
 * 
 * An early return closes anything the scope left open, rather than leaving it reading as "now".
 */
class FAnalyticsTimelineScope
{
public:
	FAnalyticsTimelineScope(const FAnalyticsTimelineScope& Other) = delete;
	FAnalyticsTimelineScope& operator=(const FAnalyticsTimelineScope&) = delete;

	/**
	 * Constructor.
	 * @param InTimeline The timeline the scope records into.
	 * @param Name The name of the span.
	 * @param Kind  The kind of the span.
	 */
	FAnalyticsTimelineScope(FAnalyticsTimeline& InTimeline, FName Name, EAnalyticsTimelineSpanKind Kind = EAnalyticsTimelineSpanKind::Work)
		: Timeline(InTimeline)
		, Handle(InTimeline.Begin(Name, Kind))
	{
	}

	~FAnalyticsTimelineScope()
	{
		Timeline.End(Handle);
	}

	/**
	 * Gets the handle associated with the scope.
	 * @return The handle associated with the scope.
	 */
	FAnalyticsTimelineSpanHandle GetHandle() const
	{
		return Handle;
	}

private:
	FAnalyticsTimeline& Timeline;
	FAnalyticsTimelineSpanHandle Handle;
};
