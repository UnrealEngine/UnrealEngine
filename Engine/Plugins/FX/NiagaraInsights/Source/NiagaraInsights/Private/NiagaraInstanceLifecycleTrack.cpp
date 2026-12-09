// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraInstanceLifecycleTrack.h"

#include "NiagaraInsightsCommon.h"
#include "NiagaraProvider.h"
#include "NiagaraTimingViewSession.h"

#include "InsightsCore/Timing/ViewModels/GraphTrackBuilder.h"
#include "InsightsCore/Timing/ViewModels/GraphTrackEvent.h"
#include "InsightsCore/Timing/ViewModels/TimingTrackViewport.h"
#include "InsightsCore/Timing/ViewModels/TooltipDrawState.h"

#define LOCTEXT_NAMESPACE "NiagaraInstanceLifecycleTrack"

namespace UE::NiagaraInsights
{

INSIGHTS_IMPLEMENT_RTTI(FNiagaraInstanceLifecycleTrack)

FNiagaraInstanceLifecycleTrack::FNiagaraInstanceLifecycleTrack(const FNiagaraTimingViewSession& InSharedData)
	: FGraphTrack(LOCTEXT("NiagaraLifecycle", "Niagara Lifecycle").ToString())
	, SharedData(InSharedData)
{
	constexpr double NumEventTypes = 4.0;

	EnabledOptions = //EGraphOptions::ShowDebugInfo |
		EGraphOptions::ShowPoints |
		EGraphOptions::ShowLines |
		EGraphOptions::ShowPolygon |
		EGraphOptions::ShowVerticalAxisGrid |
		EGraphOptions::ShowHeader;

	SetValidLocations(ETimingTrackLocation::Scrollable | ETimingTrackLocation::TopDocked | ETimingTrackLocation::BottomDocked);
	SetHeight(NumEventTypes * 10.0);

	TSharedRef<FGraphSeries> GraphSeries = MakeShared<FGraphSeries>();
	GraphSeries->SetName(TEXT("Events"));
	GraphSeries->SetColor(Common::Color_GTCostTotal);
	GraphSeries->SetBaselineY(GetHeight());
	GraphSeries->SetScaleY(GetHeight() / (NumEventTypes + 1.0));
	GraphSeries->EnableAutoZoom();
	GetSeries().Add(GraphSeries);
}

void FNiagaraInstanceLifecycleTrack::Update(const ITimingTrackUpdateContext& Context)
{
	Super::Update(Context);

	const FNiagaraProvider* Provider = SharedData.GetAnalysisSession().ReadProvider<FNiagaraProvider>(FNiagaraProvider::GetProviderName());
	if (Provider == nullptr)
	{
		return;
	}

	const FTimingTrackViewport& Viewport = Context.GetViewport();

	const TSharedPtr<FGraphSeries> GraphSeries = GetSeries()[0];
	if (GraphSeries->IsVisible())
	{
		FGraphTrackBuilder Builder(*this, *GraphSeries, Viewport);
		Provider->EnumerateComponentEvent(
			Viewport.GetStartTime(),
			Viewport.GetEndTime(),
			[&Builder, &GraphSeries](const FLifetimeEvent& LifetimeEvent)
			{
				const double Offset = double(LifetimeEvent.Payload.GetIndex()) + 0.5;
				Builder.AddEvent(LifetimeEvent.Time, 0.0, Offset, false);
			}
		);
	}
}

void FNiagaraInstanceLifecycleTrack::InitTooltip(FTooltipDrawState& InOutTooltip, const ITimingEvent& InTooltipEvent) const
{
	if (!InTooltipEvent.CheckTrack(this) || !InTooltipEvent.Is<FGraphTrackEvent>())
	{
		return;
	}

	const FGraphTrackEvent& GraphEvent = InTooltipEvent.As<FGraphTrackEvent>();
	const TSharedRef<const FGraphSeries> HoveredSeries = GraphEvent.GetSeries();

	const FNiagaraProvider* Provider = SharedData.GetAnalysisSession().ReadProvider<FNiagaraProvider>(FNiagaraProvider::GetProviderName());
	if (Provider == nullptr)
	{
		return;
	}

	InOutTooltip.ResetContent();
	InOutTooltip.AddTitle(HoveredSeries->GetName().ToString(), HoveredSeries->GetColor());

	const double EventTime = GraphEvent.GetStartTime();
	constexpr double TimeTolerance = 1e-9;

	Provider->EnumerateComponentEvent(
		EventTime - TimeTolerance,
		EventTime + TimeTolerance,
		[&InOutTooltip](const FLifetimeEvent& LifetimeEvent)
		{
			auto AddSoloStateLines =
				[&InOutTooltip](const FLifetimeEvent::FSoloState& SoloState)
				{
					InOutTooltip.AddNameValueTextLine(TEXT("bSolo"), LexToString(SoloState.bSolo));
					InOutTooltip.AddNameValueTextLine(TEXT("bForcedSolo"), LexToString(SoloState.IsForced()));
					InOutTooltip.AddNameValueTextLine(TEXT("SoloReasons"), LexToString(SoloState.SoloReasons));
				};

			switch (LifetimeEvent.Payload.GetIndex())
			{
				case 0:
				{
					const FLifetimeEvent::FActivate& Payload = LifetimeEvent.Payload.Get<FLifetimeEvent::FActivate>();
					InOutTooltip.AddNameValueTextLine(TEXT("Activate"), TEXT(""));
					InOutTooltip.AddNameValueTextLine(TEXT("Component"), LifetimeEvent.ComponentName);
					InOutTooltip.AddNameValueTextLine(TEXT("System"), LifetimeEvent.SystemName);
					InOutTooltip.AddNameValueTextLine(TEXT("bReset"), LexToString(Payload.bReset));
					InOutTooltip.AddNameValueTextLine(TEXT("bIsScalabilityCull"), LexToString(Payload.bIsScalabilityCull));
					InOutTooltip.AddNameValueTextLine(TEXT("bAwaitingActivationDueToNotReady"), LexToString(Payload.bAwaitingActivationDueToNotReady));
					AddSoloStateLines(Payload.SoloState);
					break;
				}

				case 1:
				{
					const FLifetimeEvent::FDeactivate& Payload = LifetimeEvent.Payload.Get<FLifetimeEvent::FDeactivate>();
					InOutTooltip.AddNameValueTextLine(TEXT("DeActivate"), TEXT(""));
					InOutTooltip.AddNameValueTextLine(TEXT("Component"), LifetimeEvent.ComponentName);
					InOutTooltip.AddNameValueTextLine(TEXT("System"), LifetimeEvent.SystemName);
					InOutTooltip.AddNameValueTextLine(TEXT("bImmediate"), LexToString(Payload.bImmediate));
					InOutTooltip.AddNameValueTextLine(TEXT("bIsScalabilityCull"), LexToString(Payload.bIsScalabilityCull));
					break;
				}

				case 2:
				{
					const FLifetimeEvent::FComplete& Payload = LifetimeEvent.Payload.Get<FLifetimeEvent::FComplete>();
					InOutTooltip.AddNameValueTextLine(TEXT("Complete"), TEXT(""));
					InOutTooltip.AddNameValueTextLine(TEXT("Component"), LifetimeEvent.ComponentName);
					InOutTooltip.AddNameValueTextLine(TEXT("System"), LifetimeEvent.SystemName);
					InOutTooltip.AddNameValueTextLine(TEXT("bExternalCompletion"), LexToString(Payload.bExternalCompletion));
					break;
				}

				case 3:
				{
					const FLifetimeEvent::FSoloModeChanged& Payload = LifetimeEvent.Payload.Get<FLifetimeEvent::FSoloModeChanged>();
					InOutTooltip.AddNameValueTextLine(TEXT("SoloModeChanged"), TEXT(""));
					InOutTooltip.AddNameValueTextLine(TEXT("Component"), LifetimeEvent.ComponentName);
					InOutTooltip.AddNameValueTextLine(TEXT("System"), LifetimeEvent.SystemName);
					AddSoloStateLines(Payload.SoloState);
					break;
				}
			}
		}
	);

	InOutTooltip.UpdateLayout();
}

} //namespace UE::NiagaraInsights

#undef LOCTEXT_NAMESPACE
