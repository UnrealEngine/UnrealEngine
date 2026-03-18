// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraTimingViewSession.h"
#include "NiagaraInstanceLifecycleTrack.h"
#include "NiagaraPerformanceGraphTrack.h"
#include "NiagaraProvider.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Insights/ITimingViewSession.h"

#define LOCTEXT_NAMESPACE "NiagaraTimingViewSession"

namespace UE::NiagaraInsights
{

void FNiagaraTimingViewSession::OnBeginSession(UE::Insights::Timing::ITimingViewSession& InTimingViewSession)
{
	TimingViewSession = &InTimingViewSession;

	InstanceLifecycleTrack.Reset();
	PerformanceGraphTrack.Reset();

	InTimingViewSession.OnSelectionChanged().AddRaw(this, &FNiagaraTimingViewSession::HandleTimingViewSelectionChanged);
}

void FNiagaraTimingViewSession::OnEndSession(UE::Insights::Timing::ITimingViewSession& InTimingViewSession)
{
	InTimingViewSession.OnSelectionChanged().RemoveAll(this);

	InstanceLifecycleTrack.Reset();
	PerformanceGraphTrack.Reset();
	TimingViewSession = nullptr;
	AnalysisSession   = nullptr;
}

void FNiagaraTimingViewSession::HandleTimingViewSelectionChanged(UE::Insights::Timing::ETimeChangedFlags /*Flags*/, double StartTime, double EndTime)
{
	SelectionStartTime = StartTime;
	SelectionEndTime   = EndTime;
	OnRangeChanged.Broadcast(StartTime, EndTime);
}

void FNiagaraTimingViewSession::Tick(UE::Insights::Timing::ITimingViewSession& InTimingViewSession, const TraceServices::IAnalysisSession& InAnalysisSession)
{
	AnalysisSession = &InAnalysisSession;

	const FNiagaraProvider* NiagaraProvider = InAnalysisSession.ReadProvider<FNiagaraProvider>(FNiagaraProvider::GetProviderName());

	if (NiagaraProvider)
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);

		//const FNiagaraTimelineDataPtr& TimelineData = NiagaraProvider->GetTimelineData();
		//-TODO: Check we have data

		if (!InstanceLifecycleTrack.IsValid())
		{
			PerformanceGraphTrack = MakeShared<FNiagaraPerformanceGraphTrack>(*this);
			PerformanceGraphTrack->SetVisibilityFlag(bTrackVisible);
			PerformanceGraphTrack->SetOrder((MAX_int32 / 2));
			InTimingViewSession.AddScrollableTrack(PerformanceGraphTrack);

			InstanceLifecycleTrack = MakeShared<FNiagaraInstanceLifecycleTrack>(*this);
			InstanceLifecycleTrack->SetVisibilityFlag(bTrackVisible);
			InstanceLifecycleTrack->SetOrder((MAX_int32 / 2) + 1);
			InTimingViewSession.AddScrollableTrack(InstanceLifecycleTrack);

			InTimingViewSession.InvalidateScrollableTracksOrder();
		}
	}
}

void FNiagaraTimingViewSession::ExtendFilterMenu(FMenuBuilder& InMenuBuilder)
{
	InMenuBuilder.BeginSection("NiagaraTracks", LOCTEXT("NiagaraHeader", "Niagara"));
	{
		InMenuBuilder.AddMenuEntry(
			LOCTEXT("NiagaraTimingTracks", "Niagara Tracks"),
			LOCTEXT("NiagaraTimingTracks_Tooltip", "Show/hide the Niagara track"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateRaw(this, &FNiagaraTimingViewSession::ToggleNiagaraTrack),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([this]() { return bTrackVisible; })
				),
			NAME_None,
			EUserInterfaceActionType::ToggleButton
		);
	}
	InMenuBuilder.EndSection();
}

void FNiagaraTimingViewSession::ToggleNiagaraTrack()
{
	bTrackVisible = !bTrackVisible;

	if (InstanceLifecycleTrack)
	{
		InstanceLifecycleTrack->SetVisibilityFlag(bTrackVisible);
	}
	if (PerformanceGraphTrack)
	{
		PerformanceGraphTrack->SetVisibilityFlag(bTrackVisible);
	}
}

} //namespace UE::NiagaraInsights

#undef LOCTEXT_NAMESPACE
