// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Timing/AIAwarenessTrackEvents.h"

#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"
#include "Model/AIAwarenessSharingText.h"
#include "Model/AIAwarenessViewFilter.h"
#include "Model/AIAwarenessTimeline.h"
#include "ViewModels/AIAwarenessColors.h"

namespace UE::AIAwarenessInsights::TrackEventsPrivate
{
	uint32 ToPackedColor(const FLinearColor& Color)
	{
		// The timing view unpacks event colors as linear, as TraceInsights' own tracks pack them.
		return Color.ToFColor(false).ToPackedARGB();
	}

	FLinearColor GetMeterBandColor(float Value, float ThresholdSuspicious, float ThresholdThreatened)
	{
		if (Value >= ThresholdThreatened)
		{
			return Colors::GetAlertLevelColorByOrder(3);
		}
		if (Value >= ThresholdSuspicious)
		{
			return Colors::GetAlertLevelColorByOrder(1);
		}
		return FLinearColor(0.45f, 0.45f, 0.6f);
	}

	/**
	 * Adds a span starting at Time, which ends the span still open at InOutOpenIndex. The new span stays open until the next
	 * call, or until SessionEndTime.
	 */
	FAIAwarenessTrackEvent& AddSpan(TArray<FAIAwarenessTrackEvent>& Events, int32& InOutOpenIndex, uint32 Depth, double Time, double SessionEndTime)
	{
		if (InOutOpenIndex != INDEX_NONE)
		{
			Events[InOutOpenIndex].EndTime = Time;
			Events[InOutOpenIndex].bOpenEnded = false;
		}
		InOutOpenIndex = Events.Num();

		FAIAwarenessTrackEvent& Event = Events.AddDefaulted_GetRef();
		Event.StartTime = Time;
		Event.EndTime = FMath::Max(SessionEndTime, Time);
		Event.Depth = Depth;
		Event.bOpenEnded = true;
		return Event;
	}
}

TArray<FAIAwarenessTrackEvent> UE::AIAwarenessInsights::BuildAgentTrackEvents(const FAIAwarenessTimeline& Timeline, uint64 AgentId, double SessionEndTime, const FAIAwarenessViewFilter* Filter)
{
	using namespace UE::AIAwarenessInsights::TrackEventsPrivate;

	TArray<FAIAwarenessTrackEvent> Events;

	int32 OpenAlertSpan = INDEX_NONE;
	Timeline.EnumerateAgentAlertLevels(AgentId, [&Events, &Timeline, &OpenAlertSpan, SessionEndTime](const FAIAwarenessAlertLevelRecord& Record)
	{
		FAIAwarenessTrackEvent& Event = AddSpan(Events, OpenAlertSpan, 0, Record.Time, SessionEndTime);
		Event.Color = ToPackedColor(Colors::GetAlertLevelColor(Timeline, Record.NewLevel));
		Event.Name = Timeline.GetName(NameDomains::AlertLevel, Record.NewLevel);
		Event.Details = FString::Printf(TEXT("Alert %s -> %s, target %s"), *Timeline.GetName(NameDomains::AlertLevel, Record.OldLevel), *Event.Name,
			Record.CurrentTargetId != 0 ? *Timeline.GetAgentDisplayName(Record.CurrentTargetId) : TEXT("(none)"));
	});

	Timeline.EnumerateAgentPerceived(AgentId, [&Events, &Timeline, Filter](const FAIAwarenessPerceivedRecord& Record)
	{
		if (Filter ? !Filter->IsStimulusVisible(Timeline, Record) : !Record.bSensed)
		{
			return;
		}
		FAIAwarenessTrackEvent& Event = Events.AddDefaulted_GetRef();
		Event.StartTime = Record.Time;
		Event.EndTime = Record.Time;
		Event.Depth = 1;
		const bool bIsHearing = Timeline.GetStimulusCategory(Record.Sense) == NameDomains::HearingCategory;
		const FString SenseName = bIsHearing ? FString(TEXT("Heard")) : Timeline.GetName(NameDomains::StimType, Record.Sense);
		const FLinearColor SenseColor = bIsHearing ? Colors::Heard : Colors::Sight;
		Event.Color = ToPackedColor(Record.bIsGoal ? SenseColor : Colors::IgnoredStimulus);
		Event.Name = Record.bIsGoal ? SenseName : SenseName + TEXT(" (ignored)");
		Event.Details = FString::Printf(TEXT("%s %s%s [%s] strength %.2f"), *SenseName, *Timeline.GetAgentDisplayName(Record.SourceId),
			Record.bIsGoal ? TEXT("") : TEXT(" - ignored: not goal"), *Record.Tag, Record.Strength);
	});

	Timeline.EnumerateAgentPerceptionStates(AgentId, [&Events, &Timeline, Filter](const FAIAwarenessPerceptionStateRecord& Record)
	{
		if (Filter && !Filter->IsPerceptionChangeVisible(Timeline, Record))
		{
			return;
		}
		FAIAwarenessTrackEvent& Event = Events.AddDefaulted_GetRef();
		Event.StartTime = Record.Time;
		Event.EndTime = Record.Time;
		Event.Depth = 1;
		Event.Color = ToPackedColor(FLinearColor(1.0f, 0.3f, 0.3f));
		Event.Name = Timeline.GetName(NameDomains::PerceptionState, Record.NewState);
		Event.Details = FString::Printf(TEXT("Perception of %s: %s -> %s"), *Timeline.GetAgentDisplayName(Record.TargetId),
			*Timeline.GetName(NameDomains::PerceptionState, Record.OldState), *Event.Name);
	});

	Timeline.EnumerateAgentGoals(AgentId, [&Events, &Timeline](const FAIAwarenessGoalRecord& Record)
	{
		FAIAwarenessTrackEvent& Event = Events.AddDefaulted_GetRef();
		Event.StartTime = Record.Time;
		Event.EndTime = Record.Time;
		Event.Depth = 1;
		Event.Color = ToPackedColor(FLinearColor(0.4f, 0.8f, 1.0f));
		Event.Name = TEXT("Goal");
		Event.Details = FString::Printf(TEXT("Goal -> %s%s"), Record.NewGoalId != 0 ? *Timeline.GetAgentDisplayName(Record.NewGoalId) : TEXT("(none)"),
			Record.bPropagated ? TEXT(" (propagated)") : TEXT(""));
	});

	auto IsShareShown = [&Timeline, Filter](const FAIAwarenessShareRecord& Share)
	{
		return Filter ? Filter->IsShareVisible(Timeline, Share) : Share.bAccepted;
	};

	Timeline.EnumerateAgentSharesReceived(AgentId, [&Events, &Timeline, &IsShareShown](const FAIAwarenessShareRecord& Share)
	{
		if (!IsShareShown(Share))
		{
			return;
		}
		FAIAwarenessTrackEvent& Event = Events.AddDefaulted_GetRef();
		Event.StartTime = Share.Time;
		Event.EndTime = Share.Time;
		Event.Depth = 1;
		Event.Color = ToPackedColor(Share.bAccepted ? Colors::Shared : Colors::IgnoredStimulus);
		const bool bRelayed = Share.GroupId != 0 && Share.SenderId == Share.GroupId;
		Event.Name = Share.bAccepted ? (bRelayed ? TEXT("Relayed") : TEXT("Shared")) : TEXT("Share (rejected)");
		Event.Details = FString::Printf(TEXT("Awareness of %s from %s - %s"), *Timeline.GetAgentDisplayName(Share.TargetId),
			*SharingText::DescribeShareSource(Timeline, Share), *SharingText::DescribeShareResult(Timeline, Share));
	});

	// One fan-out (every receiver of the same target at the same moment) is one event on the sender's track.
	for (const FAIAwarenessShareFanOut& FanOut : SharingText::CollectFanOuts(Timeline, AgentId, IsShareShown))
	{
		FAIAwarenessTrackEvent& Event = Events.AddDefaulted_GetRef();
		Event.StartTime = FanOut.First->Time;
		Event.EndTime = FanOut.First->Time;
		Event.Depth = 1;
		Event.Color = ToPackedColor(FanOut.AcceptedBy.IsEmpty() ? Colors::IgnoredStimulus : Colors::Shared);
		Event.Name = FString::Printf(TEXT("Shared with %d"), FanOut.AcceptedBy.Num());
		Event.Details = SharingText::DescribeFanOut(Timeline, FanOut);
	}

	Timeline.EnumerateAgentGroupReports(AgentId, [&Events, &Timeline, Filter](const FAIAwarenessGroupThreatRecord& Report)
	{
		if (Filter && !Filter->IsGroupThreatVisible(Timeline, Report))
		{
			return;
		}
		FAIAwarenessTrackEvent& Event = Events.AddDefaulted_GetRef();
		Event.StartTime = Report.Time;
		Event.EndTime = Report.Time;
		Event.Depth = 1;
		Event.Color = ToPackedColor(Report.Change == EAIAwarenessGroupThreatChangeKind::ReporterLeft ? Colors::IgnoredStimulus : Colors::Shared);
		Event.Name = Report.Change == EAIAwarenessGroupThreatChangeKind::ReporterLeft ? TEXT("Stopped reporting") : TEXT("Reported");
		Event.Details = SharingText::DescribeGroupThreat(Timeline, Report, SharingText::EGroupThreatPerspective::Reporter);
	});

	// The meter is shown as spans between changes, labelled with the value and colored by threshold band.
	int32 OpenMeterSpan = INDEX_NONE;
	Timeline.EnumerateAgentMeter(AgentId, [&Events, &OpenMeterSpan, SessionEndTime](const FAIAwarenessMeterRecord& Record)
	{
		FAIAwarenessTrackEvent& Event = AddSpan(Events, OpenMeterSpan, 2, Record.Time, SessionEndTime);
		Event.Color = ToPackedColor(GetMeterBandColor(Record.NewValue, Record.ThresholdSuspicious, Record.ThresholdThreatened));
		Event.Name = FString::Printf(TEXT("%.2f"), Record.NewValue);
		Event.Details = FString::Printf(TEXT("Alertness meter %.2f (suspicious >= %.2f, threatened >= %.2f)"), Record.NewValue, Record.ThresholdSuspicious, Record.ThresholdThreatened);
	});

	// The draw state builder expects events in start time order per depth.
	Events.StableSort([](const FAIAwarenessTrackEvent& A, const FAIAwarenessTrackEvent& B)
	{
		return A.Depth != B.Depth ? A.Depth < B.Depth : A.StartTime < B.StartTime;
	});
	return Events;
}

const FAIAwarenessTrackEvent* UE::AIAwarenessInsights::FindTrackEvent(TConstArrayView<FAIAwarenessTrackEvent> Events, uint32 Depth, double StartTime, double EndTime)
{
	for (const FAIAwarenessTrackEvent& Event : Events)
	{
		const bool bIsInstant = Event.EndTime <= Event.StartTime;
		const bool bEndsAfterStart = bIsInstant ? Event.StartTime >= StartTime : Event.EndTime > StartTime;
		if (Event.Depth == Depth && Event.StartTime <= EndTime && bEndsAfterStart)
		{
			return &Event;
		}
	}
	return nullptr;
}
