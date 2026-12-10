// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/AIAwarenessPanelRows.h"

#include "Containers/Set.h"
#include "Misc/Optional.h"
#include "Model/AIAwarenessSharingText.h"
#include "Model/AIAwarenessTimeline.h"
#include "Model/AIAwarenessViewFilter.h"
#include "ViewModels/AIAwarenessColors.h"

namespace UE::AIAwarenessInsights::PanelRowsPrivate
{
	void AddEventRow(TArray<FAIAwarenessEventRow>& Rows, double Time, const FString& Text, const FLinearColor& Color)
	{
		Rows.Add({ Time, FString::Printf(TEXT("t=%.2f  %s"), Time, *Text), Color });
	}

	void SortListRows(TArray<FAIAwarenessListRow>& Rows)
	{
		Rows.Sort([](const FAIAwarenessListRow& A, const FAIAwarenessListRow& B) { return A.Text < B.Text; });
	}

	void SortEventRows(TArray<FAIAwarenessEventRow>& Rows)
	{
		Rows.StableSort([](const FAIAwarenessEventRow& A, const FAIAwarenessEventRow& B) { return A.Time < B.Time; });
	}
}

TArray<FAIAwarenessListRow> UE::AIAwarenessInsights::BuildAgentRows(const FAIAwarenessTimeline& Timeline)
{
	TArray<FAIAwarenessListRow> Rows;
	Timeline.EnumerateAgents([&Timeline, &Rows](const FAIAwarenessAgentInfo& Agent)
	{
		if (!Timeline.IsAwarenessAgent(Agent.AgentId))
		{
			return;
		}

		const TOptional<uint8> PeakLevel = Timeline.GetPeakAlertLevel(Agent.AgentId);

		FAIAwarenessListRow& Row = Rows.AddDefaulted_GetRef();
		Row.Id = Agent.AgentId;
		Row.Text = FString::Printf(TEXT("%s  [%s]  peak: %s"), *Agent.Name, *Agent.Model,
			PeakLevel.IsSet() ? *Timeline.GetName(NameDomains::AlertLevel, PeakLevel.GetValue()) : TEXT("-"));
		Row.Color = PeakLevel.IsSet() ? Colors::GetAlertLevelColor(Timeline, PeakLevel.GetValue()) : Colors::Neutral;
	});

	PanelRowsPrivate::SortListRows(Rows);
	return Rows;
}

TArray<FAIAwarenessEventRow> UE::AIAwarenessInsights::BuildEventRows(const FAIAwarenessTimeline& Timeline, uint64 AgentId, const FAIAwarenessViewFilter& Filter)
{
	using namespace UE::AIAwarenessInsights::PanelRowsPrivate;

	TArray<FAIAwarenessEventRow> Rows;

	Timeline.EnumerateAgentPerceived(AgentId, [&Timeline, &Rows, &Filter](const FAIAwarenessPerceivedRecord& Record)
	{
		if (!Filter.IsStimulusVisible(Timeline, Record))
		{
			return;
		}
		const bool bIsHearing = Timeline.GetStimulusCategory(Record.Sense) == NameDomains::HearingCategory;
		const FString SenseName = bIsHearing ? FString(TEXT("Heard")) : Timeline.GetName(NameDomains::StimType, Record.Sense);
		FString Text = FString::Printf(TEXT("%s %s"), *SenseName, *Timeline.GetAgentDisplayName(Record.SourceId));
		if (!Record.bIsGoal)
		{
			Text += TEXT(" (ignored: not goal)");
		}
		if (!Record.Tag.IsEmpty())
		{
			Text += FString::Printf(TEXT(" [%s]"), *Record.Tag);
		}
		AddEventRow(Rows, Record.Time, Text, Record.bIsGoal ? (bIsHearing ? Colors::Heard : Colors::Sight) : Colors::IgnoredStimulus);
	});

	Timeline.EnumerateAgentPerceptionStates(AgentId, [&Timeline, &Rows, &Filter](const FAIAwarenessPerceptionStateRecord& Record)
	{
		if (!Filter.IsPerceptionChangeVisible(Timeline, Record))
		{
			return;
		}
		AddEventRow(Rows, Record.Time, FString::Printf(TEXT("Perception of %s: %s -> %s"), *Timeline.GetAgentDisplayName(Record.TargetId),
			*Timeline.GetName(NameDomains::PerceptionState, Record.OldState), *Timeline.GetName(NameDomains::PerceptionState, Record.NewState)), Colors::Neutral);
	});

	Timeline.EnumerateAgentGoals(AgentId, [&Timeline, &Rows](const FAIAwarenessGoalRecord& Record)
	{
		AddEventRow(Rows, Record.Time, FString::Printf(TEXT("Goal -> %s%s"), Record.NewGoalId != 0 ? *Timeline.GetAgentDisplayName(Record.NewGoalId) : TEXT("(none)"),
			Record.bPropagated ? TEXT(" (propagated)") : TEXT("")), Colors::Neutral);
	});

	Timeline.EnumerateAgentMeter(AgentId, [&Rows](const FAIAwarenessMeterRecord& Record)
	{
		AddEventRow(Rows, Record.Time, FString::Printf(TEXT("Alertness meter %.2f -> %.2f"), Record.OldValue, Record.NewValue), Colors::Meter);
	});

	auto IsShareShown = [&Timeline, &Filter](const FAIAwarenessShareRecord& Share)
	{
		return Filter.IsShareVisible(Timeline, Share);
	};

	Timeline.EnumerateAgentSharesReceived(AgentId, [&Timeline, &Rows, &IsShareShown](const FAIAwarenessShareRecord& Share)
	{
		if (!IsShareShown(Share))
		{
			return;
		}
		AddEventRow(Rows, Share.Time, FString::Printf(TEXT("Awareness of %s from %s - %s"), *Timeline.GetAgentDisplayName(Share.TargetId),
			*SharingText::DescribeShareSource(Timeline, Share), *SharingText::DescribeShareResult(Timeline, Share)),
			Share.bAccepted ? Colors::Shared : Colors::IgnoredStimulus);
	});

	for (const FAIAwarenessShareFanOut& FanOut : SharingText::CollectFanOuts(Timeline, AgentId, IsShareShown))
	{
		AddEventRow(Rows, FanOut.First->Time, SharingText::DescribeFanOut(Timeline, FanOut), FanOut.AcceptedBy.IsEmpty() ? Colors::IgnoredStimulus : Colors::Shared);
	}

	Timeline.EnumerateAgentGroupReports(AgentId, [&Timeline, &Rows, &Filter](const FAIAwarenessGroupThreatRecord& Report)
	{
		if (!Filter.IsGroupThreatVisible(Timeline, Report))
		{
			return;
		}
		AddEventRow(Rows, Report.Time, SharingText::DescribeGroupThreat(Timeline, Report, SharingText::EGroupThreatPerspective::Reporter),
			Report.Change == EAIAwarenessGroupThreatChangeKind::ReporterLeft ? Colors::IgnoredStimulus : Colors::Shared);
	});

	Timeline.EnumerateAgentAlertLevels(AgentId, [&Timeline, &Rows](const FAIAwarenessAlertLevelRecord& Record)
	{
		AddEventRow(Rows, Record.Time, FString::Printf(TEXT("Alert %s -> %s"),
			*Timeline.GetName(NameDomains::AlertLevel, Record.OldLevel), *Timeline.GetName(NameDomains::AlertLevel, Record.NewLevel)),
			Colors::GetAlertLevelColor(Timeline, Record.NewLevel));
	});

	SortEventRows(Rows);
	return Rows;
}

TArray<FAIAwarenessListRow> UE::AIAwarenessInsights::BuildGroupRows(const FAIAwarenessTimeline& Timeline)
{
	TArray<FAIAwarenessListRow> Rows;
	Timeline.EnumerateGroups([&Timeline, &Rows](uint64 GroupId)
	{
		TSet<uint64> Targets;
		TSet<uint64> ReportingNpcs;
		Timeline.EnumerateGroupThreats(GroupId, [&Timeline, &Targets, &ReportingNpcs](const FAIAwarenessGroupThreatRecord& Record)
		{
			Targets.Add(Record.TargetId);
			// Scripted reports come from the group itself, and Forgotten has no reporter.
			if (Timeline.IsAwarenessAgent(Record.ReporterId))
			{
				ReportingNpcs.Add(Record.ReporterId);
			}
		});
		int32 AcceptedShares = 0;
		Timeline.EnumerateGroupShares(GroupId, [&AcceptedShares](const FAIAwarenessShareRecord& Share)
		{
			AcceptedShares += Share.bAccepted ? 1 : 0;
		});

		FAIAwarenessListRow& Row = Rows.AddDefaulted_GetRef();
		Row.Id = GroupId;
		Row.Text = FString::Printf(TEXT("%s  targets: %d (from %d NPCs)  shares accepted: %d"), *SharingText::GetGroupLabel(Timeline, GroupId), Targets.Num(), ReportingNpcs.Num(), AcceptedShares);
		Row.Color = AcceptedShares > 0 || !Targets.IsEmpty() ? Colors::Shared : Colors::Neutral;
	});

	PanelRowsPrivate::SortListRows(Rows);
	return Rows;
}

TArray<FAIAwarenessEventRow> UE::AIAwarenessInsights::BuildGroupEventRows(const FAIAwarenessTimeline& Timeline, uint64 GroupId, const FAIAwarenessViewFilter& Filter)
{
	using namespace UE::AIAwarenessInsights::PanelRowsPrivate;

	TArray<FAIAwarenessEventRow> Rows;
	Timeline.EnumerateGroupThreats(GroupId, [&Timeline, &Rows, &Filter](const FAIAwarenessGroupThreatRecord& Record)
	{
		if (!Filter.IsGroupThreatVisible(Timeline, Record))
		{
			return;
		}
		const bool bAddsKnowledge = Record.Change == EAIAwarenessGroupThreatChangeKind::ReportedSeeing || Record.Change == EAIAwarenessGroupThreatChangeKind::ReportedLKP;
		AddEventRow(Rows, Record.Time, SharingText::DescribeGroupThreat(Timeline, Record, SharingText::EGroupThreatPerspective::Group),
			bAddsKnowledge ? Colors::Shared : Colors::IgnoredStimulus);
	});

	const TArray<FAIAwarenessShareFanOut> FanOuts = SharingText::CollectGroupFanOuts(Timeline, GroupId, [&Timeline, &Filter](const FAIAwarenessShareRecord& Share)
	{
		return Filter.IsShareVisible(Timeline, Share);
	});
	for (const FAIAwarenessShareFanOut& FanOut : FanOuts)
	{
		AddEventRow(Rows, FanOut.First->Time, SharingText::DescribeGroupFanOut(Timeline, FanOut), FanOut.AcceptedBy.IsEmpty() ? Colors::IgnoredStimulus : Colors::Shared);
	}

	SortEventRows(Rows);
	return Rows;
}
