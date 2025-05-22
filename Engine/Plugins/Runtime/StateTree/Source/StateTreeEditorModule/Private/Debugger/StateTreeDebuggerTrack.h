// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_STATETREE_TRACE_DEBUGGER

#include "RewindDebuggerTrack.h"
#include "SStateTreeDebuggerEventTimelineView.h"
#include "Debugger/StateTreeDebuggerTypes.h"

struct FStateTreeDebugger;

namespace UE::StateTreeDebugger
{

/**
 * Helper struct for debuggers relying on StateTree instance tracks
 */
struct FInstanceTrackHelper : public TSharedFromThis<FInstanceTrackHelper>
{
	explicit FInstanceTrackHelper(const FStateTreeInstanceDebugId InInstanceId, const TRange<double>& InViewRange);
	
	TSharedPtr<SStateTreeDebuggerEventTimelineView::FTimelineEventData> GetTimelineData() const
	{
		return TimelineData;
	}

	bool RebuildEventData(
		TNotNull<const UStateTree*> InStateTree
		, const FInstanceEventCollection& InEventCollection
		, const TRange<double>& InLifetime
		, const double InRecordingDuration
		, const bool bInActive) const;

	FStateTreeInstanceDebugId GetInstanceId() const
	{
		return InstanceId;
	}

	TSharedPtr<SWidget> CreateTimelineView()
	{
		return SNew(SStateTreeDebuggerEventTimelineView)
			.ViewRange_Lambda([WeakHelper = AsWeak()]
				{
					if (const TSharedPtr<FInstanceTrackHelper> Helper = WeakHelper.Pin())
					{
						return Helper->ViewRange;
					}
					return TRange<double>{};
				})
			.EventData_Lambda([WeakHelper = AsWeak()]()
				{
					if (const TSharedPtr<FInstanceTrackHelper> Helper = WeakHelper.Pin())
					{
						return Helper->TimelineData;
					}
					return TSharedPtr<SStateTreeDebuggerEventTimelineView::FTimelineEventData>{};
				});
	}

protected:

	FStateTreeInstanceDebugId InstanceId;
	TSharedPtr<SStateTreeDebuggerEventTimelineView::FTimelineEventData> TimelineData;
	const TRange<double>& ViewRange;
};

} // UE::StateTreeDebugger


/** Base struct for Debugger tracks to append some functionalities not available in RewindDebuggerTrack */
struct FStateTreeDebuggerBaseTrack : RewindDebugger::FRewindDebuggerTrack
{
	explicit FStateTreeDebuggerBaseTrack(const FSlateIcon& Icon, const FText& TrackName)
		: Icon(Icon)
		, TrackName(TrackName)
	{
	}

	virtual bool IsStale() const
	{
		return false;
	}

	virtual void MarkAsStale()
	{
	}

	virtual void OnSelected()
	{
	}

protected:
	virtual FSlateIcon GetIconInternal() override
	{
		return Icon;
	}

	virtual FName GetNameInternal() const override
	{
		return FName(TrackName.ToString());
	}

	virtual FText GetDisplayNameInternal() const override
	{
		return TrackName;
	}

	FSlateIcon Icon;
	FText TrackName;
};

/** Track used to represent timeline events for a single StateTree instance. */
struct FStateTreeDebuggerInstanceTrack : FStateTreeDebuggerBaseTrack
{
	explicit FStateTreeDebuggerInstanceTrack(
		const TSharedRef<FStateTreeDebugger>& InDebugger,
		const FStateTreeInstanceDebugId InInstanceId,
		const FText& InName,
		const TRange<double>& InViewRange);

	virtual void OnSelected() override;
	virtual void MarkAsStale() override
	{
		bIsStale = true;
	}

	virtual bool IsStale() const override
	{
		return bIsStale;
	}

protected:
	virtual bool UpdateInternal() override;
	virtual TSharedPtr<SWidget> GetTimelineViewInternal() override;

private:
	
	TSharedRef<FStateTreeDebugger> StateTreeDebugger;
	TSharedRef<UE::StateTreeDebugger::FInstanceTrackHelper> InstanceTrackHelper;
	TSharedPtr<const UE::StateTreeDebugger::FInstanceDescriptor> Descriptor;
	bool bIsStale = false;
};


/** Parent track of all the statetree instance tracks sharing the same execution context owner */
struct FStateTreeDebuggerOwnerTrack : FStateTreeDebuggerBaseTrack
{
	explicit FStateTreeDebuggerOwnerTrack(const FText& InInstanceName);

	void AddSubTrack(const TSharedPtr<FStateTreeDebuggerInstanceTrack>& InSubTrack)
	{
		SubTracks.Emplace(InSubTrack);
	}

	int32 NumSubTracks() const
	{
		return SubTracks.Num();
	}

	virtual void MarkAsStale() override;
	virtual bool IsStale() const override;

protected:
	virtual bool UpdateInternal() override;
	virtual void IterateSubTracksInternal(TFunction<void(TSharedPtr<FRewindDebuggerTrack> SubTrack)> InIteratorFunction) override;

private:
	TArray<TSharedPtr<FStateTreeDebuggerInstanceTrack>> SubTracks;
};

#endif // WITH_STATETREE_TRACE_DEBUGGER