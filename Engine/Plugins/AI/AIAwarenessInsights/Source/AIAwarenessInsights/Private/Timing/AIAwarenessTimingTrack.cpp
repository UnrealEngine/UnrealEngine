// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Timing/AIAwarenessTimingTrack.h"

#include "Algo/StableSort.h"
#include "InsightsCore/Timing/ViewModels/TimingEvent.h"
#include "InsightsCore/Timing/ViewModels/TimingEventSearch.h"
#include "InsightsCore/Timing/ViewModels/TimingTrackViewport.h"
#include "InsightsCore/Timing/ViewModels/TooltipDrawState.h"
#include "InsightsCore/Filter/ViewModels/Filters.h"
#include "InsightsCore/Filter/ViewModels/IFilterExecutor.h"
#include "Math/UnrealMathUtility.h"
#include "Model/AIAwarenessViewFilter.h"
#include "Model/AIAwarenessProvider.h"
#include "TraceServices/Model/AnalysisSession.h"

INSIGHTS_IMPLEMENT_RTTI(FAIAwarenessTimingTrack)

namespace UE::AIAwarenessInsights::Private
{
	/**
	 * Data for the timing view's quick find filters. Awareness events are not timers, so timer fields (Timer Name and Timer
	 * Id are int64 timer ids) and metadata are not supplied; filters on fields without data don't match.
	 */
	class FTrackFilterContext : public UE::Insights::FBaseFilterContext
	{
	public:
		FTrackFilterContext(const FString& InTrackName, double InStartTime, double InEndTime)
			: TrackName(InTrackName)
			, StartTime(InStartTime)
			, EndTime(InEndTime)
		{
		}

		virtual bool HasData(int32 Key) const override
		{
			return GetDataType(Key) != UE::Insights::EFilterDataType::Void;
		}

		virtual UE::Insights::EFilterDataType GetDataType(int32 Key) const override
		{
			using UE::Insights::EFilterField;
			switch (Key)
			{
			case static_cast<int32>(EFilterField::StartTime):
			case static_cast<int32>(EFilterField::EndTime):
			case static_cast<int32>(EFilterField::Duration):
				return UE::Insights::EFilterDataType::Double;
			case static_cast<int32>(EFilterField::TrackName):
				return UE::Insights::EFilterDataType::String;
			default:
				return UE::Insights::EFilterDataType::Void;
			}
		}

		virtual double GetDataAsDouble(int32 Key) const override
		{
			using UE::Insights::EFilterField;
			switch (Key)
			{
			case static_cast<int32>(EFilterField::StartTime):
				return StartTime;
			case static_cast<int32>(EFilterField::EndTime):
				return EndTime;
			case static_cast<int32>(EFilterField::Duration):
				return EndTime - StartTime;
			default:
				return 0.0;
			}
		}

		virtual const FString& GetDataAsString(int32 Key) const override
		{
			return Key == static_cast<int32>(UE::Insights::EFilterField::TrackName) ? TrackName : EmptyString;
		}

	private:
		const FString& TrackName;
		double StartTime = 0.0;
		double EndTime = 0.0;
	};
}

FAIAwarenessTimingTrack::FAIAwarenessTimingTrack(const TraceServices::IAnalysisSession& InAnalysisSession, uint64 InAgentId, const FString& InName, const FAIAwarenessViewFilter* InViewFilter)
	: FTimingEventsTrack(InName)
	, AnalysisSession(InAnalysisSession)
	, AgentId(InAgentId)
	, ViewFilter(InViewFilter)
{
}

void FAIAwarenessTimingTrack::RefreshEvents()
{
	TraceServices::FAnalysisSessionReadScope SessionReadScope(AnalysisSession);
	SessionDuration = AnalysisSession.GetDurationSeconds();
	const FAIAwarenessProvider* Provider = ReadAIAwarenessProvider(AnalysisSession);
	if (!Provider)
	{
		return;
	}

	const FAIAwarenessTimeline& Timeline = Provider->GetTimeline();
	const uint32 FilterSerial = ViewFilter ? ViewFilter->GetChangeSerial() : 0;
	if (Timeline.GetChangeSerial() == CachedSerial && FilterSerial == CachedFilterSerial)
	{
		return;
	}
	CachedSerial = Timeline.GetChangeSerial();
	CachedFilterSerial = FilterSerial;
	Events = UE::AIAwarenessInsights::BuildAgentTrackEvents(Timeline, AgentId, SessionDuration, ViewFilter);
}

double FAIAwarenessTimingTrack::GetEndTime(const FAIAwarenessTrackEvent& Event) const
{
	return Event.bOpenEnded ? FMath::Max(Event.StartTime, SessionDuration) : Event.EndTime;
}

void FAIAwarenessTimingTrack::BuildDrawState(ITimingEventsTrackDrawStateBuilder& Builder, const ITimingTrackUpdateContext& Context)
{
	RefreshEvents();

	const FTimingTrackViewport& Viewport = Context.GetViewport();
	for (const FAIAwarenessTrackEvent& Event : Events)
	{
		const double EndTime = GetEndTime(Event);
		if (EndTime >= Viewport.GetStartTime() && Event.StartTime <= Viewport.GetEndTime())
		{
			Builder.AddEvent(Event.StartTime, EndTime, Event.Depth, *Event.Name, 0, Event.Color);
		}
	}
}

const TSharedPtr<const ITimingEvent> FAIAwarenessTimingTrack::SearchEvent(const FTimingEventSearchParameters& InSearchParameters) const
{
	using FSearch = TTimingEventSearch<const FAIAwarenessTrackEvent*>;

	// Events are sorted by depth, then time; visit the candidates in time order, in the requested direction.
	TArray<const FAIAwarenessTrackEvent*> Candidates;
	for (const FAIAwarenessTrackEvent& Event : Events)
	{
		// Span ends are exclusive, as in FindTrackEvent, so a search at a transition finds the span that starts there.
		// An event without length matches at its own time.
		const double EndTime = GetEndTime(Event);
		const bool bEndsAfterStart = EndTime > InSearchParameters.StartTime || (EndTime == Event.StartTime && EndTime >= InSearchParameters.StartTime);
		if (bEndsAfterStart && Event.StartTime <= InSearchParameters.EndTime)
		{
			Candidates.Add(&Event);
		}
	}
	const bool bForward = InSearchParameters.SearchDirection == FTimingEventSearchParameters::ESearchDirection::Forward;
	Algo::StableSort(Candidates, [bForward](const FAIAwarenessTrackEvent* A, const FAIAwarenessTrackEvent* B)
	{
		return bForward ? A->StartTime < B->StartTime : A->StartTime > B->StartTime;
	});

	TSharedPtr<const ITimingEvent> FoundEvent;
	FSearch::Search(InSearchParameters,
		[this, &Candidates](FSearch::FContext& Context)
		{
			for (const FAIAwarenessTrackEvent* Event : Candidates)
			{
				Context.Check(Event->StartTime, GetEndTime(*Event), Event->Depth, Event);
				if (!Context.ShouldContinueSearching())
				{
					break;
				}
			}
		},
		// The timing view's quick find filter.
		[this, &InSearchParameters](double StartTime, double EndTime, uint32 Depth, const FAIAwarenessTrackEvent* const&)
		{
			if (!InSearchParameters.FilterExecutor.IsValid())
			{
				return true;
			}
			const UE::AIAwarenessInsights::Private::FTrackFilterContext FilterContext(GetName(), StartTime, EndTime);
			return InSearchParameters.FilterExecutor->ApplyFilters(FilterContext);
		},
		[this, &FoundEvent](double StartTime, double EndTime, uint32 Depth, const FAIAwarenessTrackEvent* const&)
		{
			// Type 0, as in BuildDrawState, so event filters made from a found event match the drawn events.
			FoundEvent = MakeShared<FTimingEvent>(SharedThis(this), StartTime, EndTime, Depth, 0);
		},
		FSearch::NoMatch);
	return FoundEvent;
}

void FAIAwarenessTimingTrack::InitTooltip(FTooltipDrawState& InOutTooltip, const ITimingEvent& InTooltipEvent) const
{
	if (!InTooltipEvent.CheckTrack(this) || !InTooltipEvent.Is<FTimingEvent>())
	{
		return;
	}

	// Probing at the start alone is unambiguous because FindTrackEvent treats span ends as exclusive.
	const FTimingEvent& TooltipEvent = InTooltipEvent.As<FTimingEvent>();
	const FAIAwarenessTrackEvent* Found = UE::AIAwarenessInsights::FindTrackEvent(Events, TooltipEvent.GetDepth(), TooltipEvent.GetStartTime(), TooltipEvent.GetStartTime());
	if (!Found)
	{
		return;
	}

	InOutTooltip.Reset();
	InOutTooltip.AddTitle(Found->Name);
	InOutTooltip.AddNameValueTextLine(TEXT("Time:"), FString::Printf(TEXT("%.3f s"), Found->StartTime));
	InOutTooltip.AddTextLine(Found->Details, FLinearColor::White);
	InOutTooltip.UpdateLayout();
}
