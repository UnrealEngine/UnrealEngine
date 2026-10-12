// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/StringFwd.h"
#include "Containers/ArrayView.h"
#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "Math/Color.h"

#include <atomic>

/** Streams whose component details are expanded: empty for none, "*" for all, or "Name1,Name2" for the streams
 *  whose name contains any of them, case-insensitive (see UE::StateStream::IsStreamExpanded). */
extern STATESTREAM_API TAutoConsoleVariable<FString> CVarStateStreamDebugExpand;

namespace UE::StateStream
{

class IStateStreamDebugRenderer;

/** Counts of the render commands still sent outside state streams, per type, for 'stat statestream'. */
class FStateStreamDebugElements
{
public:
	/** Frames a MarkActive stays live. Two, because the stat draws after the frame's enqueues. */
	static constexpr uint64 ActiveFrameWindow = 2;

	/** Called each frame the stat draws, so counting only costs anything while it is shown. */
	void MarkActive()
	{
		ActiveUntilFrame.store(GFrameCounter + ActiveFrameWindow, std::memory_order_relaxed);
	}

	/** Lock-free, any thread. Compares against a deadline, so a MarkActive racing between the two reads
	 *  cannot wrap around. */
	bool IsActive() const
	{
		return GFrameCounter < ActiveUntilFrame.load(std::memory_order_relaxed);
	}

	/** Thread-safe. No-op while the stat is hidden. */
	void AddDebugElements(const FString& ElementType, const uint32 NumElements)
	{
		if (!IsActive())
		{
			return;
		}
		UE::TUniqueLock Lock(CountsLock);
		if (uint32* ElementCount = DebugElementsCounts.Find(ElementType))
		{
			*ElementCount += NumElements;
		}
		else
		{
			DebugElementsCounts.Add(ElementType, NumElements);
		}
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

	/** First GFrameCounter past the last MarkActive's window. Starts at 0 so nothing is counted before the stat
	 *  first draws. */
	std::atomic<uint64> ActiveUntilFrame{ 0 };
};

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

	/** Shown when a group has more items than stats.MaxPerGroup allows. */
	virtual void DrawMoreItemsMessage(int32 NumMoreItems)
	{
		TStringBuilder<256> Message;
		Message.Appendf(TEXT("[%d more stats. Use the stats.MaxPerGroup CVar to increase the limit]"), NumMoreItems);
		DrawText(*Message, FColor::Yellow);
	}

	/** From the stats.MaxPerGroup CVar */
	STATESTREAM_API static int32 GetMaxItemsPerGroup();

	virtual ~IStateStreamDebugRenderer() {}

	/** The global counts. A function-local static, so it has no cross-module init order. */
	STATESTREAM_API static FStateStreamDebugElements& GetDebugElements();
};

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
