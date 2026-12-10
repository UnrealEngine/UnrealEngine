// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/StringFwd.h"
#include "Containers/ArrayView.h"
#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformAtomics.h"
#include "HAL/PlatformTime.h"
#include "Math/Color.h"

#include <atomic>

/** Streams whose component details are expanded: empty for none, "*" for all, or "Name1,Name2" for the streams
 *  whose name contains any of them, case-insensitive (see UE::StateStream::IsStreamExpanded). */
extern STATESTREAM_API TAutoConsoleVariable<FString> CVarStateStreamDebugExpand;

namespace UE::StateStream
{

class IStateStreamDebugRenderer;

/** Frames 'stat statestream' last drew in: what it shows is only gathered while it is shown */
class FActiveStatWindow
{
public:
	/** Frames a MarkActive stays live. Two, because the stat draws after the frame's enqueues. */
	static constexpr uint64 ActiveFrameWindow = 2;

	/** Called each frame the stat draws */
	void MarkActive()
	{
		ActiveUntilFrame.store(GFrameCounter + ActiveFrameWindow, std::memory_order_relaxed);
	}

	/** Lock-free, any thread. Compares against a deadline, so a MarkActive racing between the two reads cannot wrap around. The
	 *  game thread's frame counter is read as one atomic load: another thread sees it a frame early or late at worst, which only
	 *  moves the window's edge by a frame. */
	FORCEINLINE bool IsActive() const
	{
		const uint64 FrameCounter = static_cast<uint64>(FPlatformAtomics::AtomicRead(reinterpret_cast<const volatile int64*>(&GFrameCounter)));
		return FrameCounter < ActiveUntilFrame.load(std::memory_order_relaxed);
	}

private:
	/** First GFrameCounter past the last MarkActive's window. Starts at 0 so nothing is gathered before the stat first draws. */
	std::atomic<uint64> ActiveUntilFrame{ 0 };
};

/** Counts of the render commands still sent outside state streams, per type, for 'stat statestream'. */
class FStateStreamDebugElements : public FActiveStatWindow
{
public:
	/** Thread-safe. No-op while the stat is hidden. */
	void AddDebugElements(const FString& ElementType, const uint32 NumElements)
	{
		if (!IsActive())
		{
			return;
		}
		UE::TUniqueLock Lock(CountsLock);
		DebugElementsCounts.FindOrAdd(ElementType) += NumElements;
	}

	/** Thread-safe. */
	void ResetDebugElements()
	{
		UE::TUniqueLock Lock(CountsLock);
		DebugElementsCounts.Reset();
	}

	/** Draws a snapshot taken under the lock, so the renderer runs lock-free. */
	STATESTREAM_API void DrawDebugElements(const FString& DebugName, IStateStreamDebugRenderer& DebugRenderer) const;

private:
	mutable UE::FMutex CountsLock;

	/** Count per render command type */
	TMap<FString,uint32> DebugElementsCounts;
};

/** A step of a producer lane timed for 'stat statestream' */
enum class EProducerTimingStep : uint8
{
	/** Opening the lane's tick, the retirement of the ticks the consumers are done with included */
	Open,

	/** Closing the lane's tick: the writes go to the ticks, which are published */
	Close,

	/** Writing through the batch functions of the entity streams (TEntityStateStream::AddEntityBatch and the like) */
	Write,

	Num
};

/** A step of a consumer type timed for 'stat statestream' */
enum class EConsumerTimingStep : uint8
{
	/** Taking in the ticks the producers published */
	Apply,

	/** Blending the streams to the frame's time */
	Blend,

	/** Walking the streams' entities and components (TEntityConsumerQueries) */
	Query,

	Num
};

/** The time the producers and consumers spend in their main steps, for 'stat statestream'. Measured only while the stat is
 *  shown (MarkActive), lock-free from any thread, and averaged over a window of frames: a producer's per game frame, all its
 *  ticks summed, a consumer's per consumer frame. */
class FStateStreamTimings : public FActiveStatWindow
{
public:
	/** Frames a window averages */
	static constexpr uint64 WindowFrames = 30;

	/** Add the cycles a lane's producer, or a consumer type's consumer, spent in a step */
	FORCEINLINE void AddStepCycles(const uint32 LaneId, const EProducerTimingStep Step, const uint64 Cycles);
	FORCEINLINE void AddStepCycles(const uint32 ConsumerTypeId, const EConsumerTimingStep Step, const uint64 Cycles);

	/** Count a tick a lane closed */
	FORCEINLINE void AddProducerTick(const uint32 LaneId);

	/** Count a frame a consumer type ended */
	FORCEINLINE void AddConsumerFrame(const uint32 ConsumerTypeId);

	/** Draw the producers and consumers timed in the last window, a row each. Game thread. */
	STATESTREAM_API void DrawDebugTimings(IStateStreamDebugRenderer& DebugRenderer);

private:
	/** Lanes and consumer types timed at most: see MaxLanes and MaxConsumerTypes */
	static constexpr uint32 MaxTimedTypes = 64;

	/** Steps of a producer or a consumer at most */
	static constexpr int32 MaxTimedSteps = static_cast<int32>(EConsumerTimingStep::Num) > static_cast<int32>(EProducerTimingStep::Num)
		? static_cast<int32>(EConsumerTimingStep::Num) : static_cast<int32>(EProducerTimingStep::Num);

	/** One producer lane's or consumer type's counts since the window started */
	struct FTimingCounters
	{
		/** Cycles per step */
		std::atomic<uint64> StepCycles[MaxTimedSteps] = {};

		/** Ticks closed, or frames ended */
		std::atomic<uint32> NumPasses = 0;
	};

	/** One producer lane's or consumer type's milliseconds over the last window */
	struct FTimingAverages
	{
		/** Milliseconds per step: per game frame for a producer, per consumer frame for a consumer */
		double StepMilliseconds[MaxTimedSteps] = {};

		/** Ticks closed, or frames ended, per frame */
		double PassesPerFrame = 0.0;

		/** Whether it ran in the window */
		bool bWasActive = false;
	};

	/** Close the window when it spans WindowFrames: its counts become the averages shown, and the next window starts */
	void CloseTimingWindow();

	/** Draw one side's rows: a header of Columns (a type, its passes, its steps, the total), Line, then a row per type timed.
	 *  GetTypeName gives a type's name, null when unregistered. */
	static void DrawTimedRows(IStateStreamDebugRenderer& DebugRenderer, TConstArrayView<FStringView> Columns, const TCHAR* Line,
		const FTimingAverages (&Averages)[MaxTimedTypes], const int32 NumSteps, const char* (*GetTypeName)(uint32));

	/** The counts of the window, per lane and per consumer type */
	FTimingCounters ProducerCounters[MaxTimedTypes];
	FTimingCounters ConsumerCounters[MaxTimedTypes];

	/** The averages of the last closed window, per lane and per consumer type. Game thread. */
	FTimingAverages ProducerAverages[MaxTimedTypes];
	FTimingAverages ConsumerAverages[MaxTimedTypes];

	/** GFrameCounter when the window started. Game thread. */
	uint64 WindowStartFrame = 0;

	/** GFrameCounter of the last frame the timings were drawn. Game thread. */
	uint64 LastDrawnFrame = 0;
};

/** Times the scope as a step of a producer lane (EProducerTimingStep) or a consumer type (EConsumerTimingStep) while the
 *  timings are active (see FStateStreamTimings) */
template<typename StepType>
class TScopedStepTiming
{
public:
	TScopedStepTiming(const uint32 InTypeId, const StepType InStep);

	/** Adds the scope's cycles */
	~TScopedStepTiming();

private:
	/** The lane or consumer type timed */
	uint32 TypeId;

	/** The step timed */
	StepType Step;

	/** Cycles when the scope started, 0 while the timings are inactive */
	uint64 StartCycles;
};
using FScopedProducerTiming = TScopedStepTiming<EProducerTimingStep>;
using FScopedConsumerTiming = TScopedStepTiming<EConsumerTimingStep>;

/** True when 'stat statestream' shows StreamName's details: r.StateStream.DebugExpand is "*", or one of its
 *  comma-separated tokens is part of the name (case-insensitive, so "Light" expands LightSceneEntity). Game thread. */
STATESTREAM_API bool IsStreamExpanded(const TCHAR* StreamName);

/** Draws state stream debug data, one cursor-advancing line at a time. */
class IStateStreamDebugRenderer
{
public:
	/** A full line of text, with no columns. */
	virtual void DrawText(const FStringView& Text, const FColor& Color) = 0;

	/** A row of Repetition column groups of Values.Num() / Repetition columns each. The first column of a group
	 *  is the left-justified name, the rest are right-justified values. No-op by default, rather than misaligned. */
	virtual void DrawRow(TConstArrayView<FStringView> Values, const FColor& LabelColor, const FColor& ValueColor, int32 Repetition = 1) {}

	/** Column names for one group, tiled Repetition times to match DrawRow. No-op by default. */
	virtual void DrawHeader(TConstArrayView<FStringView> ColumnNames, const FColor& Color, int32 Repetition = 1) {}

	/** DrawRow of strings, in one color */
	void DrawRowValues(TConstArrayView<FString> Values, const FColor& Color, const int32 Repetition = 1)
	{
		TArray<FStringView, TInlineAllocator<16>> Views;
		for (const FString& Value : Values)
		{
			Views.Add(Value);
		}
		DrawRow(Views, Color, Color, Repetition);
	}

	/** Shown when a group has more items than stats.MaxPerGroup allows. */
	virtual void DrawMoreItemsMessage(int32 NumMoreItems)
	{
		TStringBuilder<256> Message;
		Message.Appendf(TEXT("[%d more stats. Use the stats.MaxPerGroup CVar to increase the limit]"), NumMoreItems);
		DrawText(*Message, FColor::Yellow);
	}

	/** From the stats.MaxPerGroup CVar */
	STATESTREAM_API static int32 GetMaxItemsPerGroup();

	/** A size for display: bytes, KB or MB */
	STATESTREAM_API static FString FormatMemorySize(const uint64 Bytes);

	virtual ~IStateStreamDebugRenderer() {}

	/** The global counts. A function-local static, so it has no cross-module init order. */
	STATESTREAM_API static FStateStreamDebugElements& GetDebugElements();

	/** The global timings, like GetDebugElements */
	STATESTREAM_API static FStateStreamTimings& GetDebugTimings();
};

//~ FStateStreamTimings

FORCEINLINE void FStateStreamTimings::AddStepCycles(const uint32 LaneId, const EProducerTimingStep Step, const uint64 Cycles)
{
	if (LaneId < MaxTimedTypes)
	{
		ProducerCounters[LaneId].StepCycles[static_cast<int32>(Step)].fetch_add(Cycles, std::memory_order_relaxed);
	}
}

FORCEINLINE void FStateStreamTimings::AddStepCycles(const uint32 ConsumerTypeId, const EConsumerTimingStep Step, const uint64 Cycles)
{
	if (ConsumerTypeId < MaxTimedTypes)
	{
		ConsumerCounters[ConsumerTypeId].StepCycles[static_cast<int32>(Step)].fetch_add(Cycles, std::memory_order_relaxed);
	}
}

FORCEINLINE void FStateStreamTimings::AddProducerTick(const uint32 LaneId)
{
	if (LaneId < MaxTimedTypes && IsActive())
	{
		ProducerCounters[LaneId].NumPasses.fetch_add(1, std::memory_order_relaxed);
	}
}

FORCEINLINE void FStateStreamTimings::AddConsumerFrame(const uint32 ConsumerTypeId)
{
	if (ConsumerTypeId < MaxTimedTypes && IsActive())
	{
		ConsumerCounters[ConsumerTypeId].NumPasses.fetch_add(1, std::memory_order_relaxed);
	}
}

//~ TScopedStepTiming

template<typename StepType>
TScopedStepTiming<StepType>::TScopedStepTiming(const uint32 InTypeId, const StepType InStep)
	: TypeId(InTypeId)
	, Step(InStep)
	, StartCycles(IStateStreamDebugRenderer::GetDebugTimings().IsActive() ? FPlatformTime::Cycles64() : 0)
{
}

template<typename StepType>
TScopedStepTiming<StepType>::~TScopedStepTiming()
{
	if (StartCycles != 0)
	{
		IStateStreamDebugRenderer::GetDebugTimings().AddStepCycles(TypeId, Step, FPlatformTime::Cycles64() - StartCycles);
	}
}

/** Count render commands of a type. Checks IsActive first so every enqueue does not build an FString. */
inline void DebugElementCount(const TCHAR* DebugName, const uint32 NumElements)
{
	FStateStreamDebugElements& Elements = IStateStreamDebugRenderer::GetDebugElements();
	if (!Elements.IsActive())
	{
		return;
	}
	Elements.AddDebugElements(FString(DebugName), NumElements);
}

}
