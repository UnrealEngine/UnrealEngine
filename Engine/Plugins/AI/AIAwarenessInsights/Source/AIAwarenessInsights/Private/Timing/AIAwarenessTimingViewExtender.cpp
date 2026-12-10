// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Timing/AIAwarenessTimingViewExtender.h"

#include "Containers/Array.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "InsightsCore/Timing/ViewModels/ITimingViewSession.h"
#include "Insights/SpatialProfiler/ISpatialPlotViewExtender.h"
#include "InsightsCore/Timing/ViewModels/BaseTimingTrack.h"
#include "Model/AIAwarenessViewFilter.h"
#include "Model/AIAwarenessProvider.h"
#include "Templates/Tuple.h"
#include "Timing/AIAwarenessTimingTrack.h"
#include "TraceServices/Model/AnalysisSession.h"

#define LOCTEXT_NAMESPACE "AIAwarenessTimingViewExtender"

void FAIAwarenessTimingViewExtender::OnBeginSession(UE::Insights::Timing::ITimingViewSession& InSession)
{
	Views.Add(&InSession, FViewState());
}

void FAIAwarenessTimingViewExtender::OnEndSession(UE::Insights::Timing::ITimingViewSession& InSession)
{
	Views.Remove(&InSession);
}

void FAIAwarenessTimingViewExtender::Tick(const UE::Insights::Timing::FTimingViewExtenderTickParams& Params)
{
	FViewState* View = Views.Find(&Params.Session);
	if (!View || !Params.AnalysisSession)
	{
		return;
	}

	const TraceServices::IAnalysisSession& AnalysisSession = *Params.AnalysisSession;
	TraceServices::FAnalysisSessionReadScope SessionReadScope(AnalysisSession);
	const FAIAwarenessProvider* Provider = ReadAIAwarenessProvider(AnalysisSession);
	if (!Provider)
	{
		return;
	}

	const FAIAwarenessTimeline& Timeline = Provider->GetTimeline();
	const uint32 FilterSerial = ViewFilter ? ViewFilter->GetChangeSerial() : 0;
	if (Timeline.GetChangeSerial() == View->CachedSerial && FilterSerial == View->CachedFilterSerial)
	{
		return;
	}
	View->CachedSerial = Timeline.GetChangeSerial();
	View->CachedFilterSerial = FilterSerial;

	// Order tracks by the agent's first alert level increase, so the first NPCs to escalate are on top. Agents that have
	// not escalated yet can move up when they do, so every track is reordered, not only new ones.
	TArray<TPair<double, uint64>> AgentsByEscalation;
	Timeline.EnumerateAgents([&Timeline, &AgentsByEscalation](const FAIAwarenessAgentInfo& Agent)
	{
		if (!Timeline.IsAwarenessAgent(Agent.AgentId))
		{
			return;
		}
		double FirstEscalation = TNumericLimits<double>::Max();
		Timeline.EnumerateAgentAlertLevels(Agent.AgentId, [&Timeline, &FirstEscalation](const FAIAwarenessAlertLevelRecord& Record)
		{
			if (FirstEscalation == TNumericLimits<double>::Max() && Timeline.GetOrder(UE::AIAwarenessInsights::NameDomains::AlertLevel, Record.NewLevel) > Timeline.GetOrder(UE::AIAwarenessInsights::NameDomains::AlertLevel, Record.OldLevel))
			{
				FirstEscalation = Record.Time;
			}
		});
		AgentsByEscalation.Emplace(FirstEscalation, Agent.AgentId);
	});
	AgentsByEscalation.Sort([](const TPair<double, uint64>& A, const TPair<double, uint64>& B)
	{
		return A.Key != B.Key ? A.Key < B.Key : A.Value < B.Value;
	});

	bool bOrderChanged = false;
	for (int32 Index = 0; Index < AgentsByEscalation.Num(); ++Index)
	{
		const uint64 AgentId = AgentsByEscalation[Index].Value;
		const int32 Order = FTimingTrackOrder::Last + Index;
		TSharedPtr<FAIAwarenessTimingTrack>& Track = View->TracksByAgent.FindOrAdd(AgentId);
		if (!Track)
		{
			const FAIAwarenessAgentInfo* Agent = Timeline.FindAgent(AgentId);
			const FString TrackName = FString::Printf(TEXT("AI: %s [%s]"), *Timeline.GetAgentDisplayName(AgentId), Agent ? *Agent->Model : TEXT(""));
			Track = MakeShared<FAIAwarenessTimingTrack>(AnalysisSession, AgentId, TrackName, ViewFilter);
			Track->SetOrder(Order);
			Track->SetVisibilityFlag(bTracksVisible);
			Params.Session.AddScrollableTrack(Track);
			bOrderChanged = true;
		}
		else if (Track->GetOrder() != Order)
		{
			Track->SetOrder(Order);
			bOrderChanged = true;
		}
		Track->SetDirtyFlag();
	}

	if (bOrderChanged)
	{
		Params.Session.InvalidateScrollableTracksOrder();
	}
}

void FAIAwarenessTimingViewExtender::ExtendOtherTracksFilterMenu(UE::Insights::Timing::ITimingViewSession& InSession, FMenuBuilder& InMenuBuilder)
{
	InMenuBuilder.BeginSection("AIAwareness", LOCTEXT("MenuSection", "AI Awareness"));
	InMenuBuilder.AddMenuEntry(
		LOCTEXT("ShowTracks", "AI Awareness Tracks"),
		LOCTEXT("ShowTracksTooltip", "Shows/hides one track per AI agent: alert level, heard stimuli, perception, goals and alertness meter."),
		FSlateIcon(),
		FUIAction(
			FExecuteAction::CreateLambda([this]() { SetTracksVisible(!bTracksVisible); }),
			FCanExecuteAction(),
			FIsActionChecked::CreateLambda([this]() { return bTracksVisible; })),
		NAME_None,
		EUserInterfaceActionType::ToggleButton);
	InMenuBuilder.EndSection();
}

bool FAIAwarenessTimingViewExtender::JumpSpatialViewTo(double Time)
{
	// The Spatial Insights window names its timing view after its tab; that view's time marker drives the Spatial layers.
	for (const TPair<UE::Insights::Timing::ITimingViewSession*, FViewState>& Pair : Views)
	{
		if (Pair.Key->GetName() == UE::Insights::SpatialProfiler::SpatialProfilerTabId)
		{
			Pair.Key->SetAndCenterOnTimeMarker(Time);
			return true;
		}
	}
	return false;
}

void FAIAwarenessTimingViewExtender::SetTracksVisible(bool bInVisible)
{
	bTracksVisible = bInVisible;
	for (const TPair<UE::Insights::Timing::ITimingViewSession*, FViewState>& View : Views)
	{
		for (const TPair<uint64, TSharedPtr<FAIAwarenessTimingTrack>>& Pair : View.Value.TracksByAgent)
		{
			Pair.Value->SetVisibilityFlag(bInVisible);
		}
	}
}

#undef LOCTEXT_NAMESPACE
