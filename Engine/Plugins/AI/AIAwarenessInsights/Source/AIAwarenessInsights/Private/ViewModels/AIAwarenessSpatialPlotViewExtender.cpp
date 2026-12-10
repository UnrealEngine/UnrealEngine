// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViewModels/AIAwarenessSpatialPlotViewExtender.h"

#include "Containers/Set.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IObjectTrackingProvider.h"
#include "Insights/IUnrealInsightsModule.h"
#include "InsightsCore/Timing/ViewModels/TooltipDrawState.h"
#include "Modules/ModuleManager.h"
#include "Math/Color.h"
#include "Model/AIAwarenessViewFilter.h"
#include "Model/AIAwarenessProvider.h"
#include "Model/AIAwarenessSelection.h"
#include "Model/AIAwarenessSharingText.h"
#include "Timing/AIAwarenessTimingViewExtender.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "ViewModels/AIAwarenessColors.h"
#include "ViewModels/AIAwarenessPlotGeometry.h"
#include "Widgets/SAIAwarenessControlPanel.h"

#define LOCTEXT_NAMESPACE "AIAwarenessSpatialPlotViewExtender"

namespace UE::AIAwarenessInsights::Private
{
	// Dashes are counted per line rather than measured in world units, so a long line or a large circle stays cheap to draw.
	constexpr int32 LineDashCount = 16;
	// Reports up to the group are dotted so they read as secondary to the solid share lines coming down.
	constexpr double ReportDotFraction = 0.25;
	constexpr float SolidThickness = 2.0f;
	constexpr float DashedThickness = 1.5f;

	// Agent halo: a near-zero-radius circle drawn with a thick line renders as a disc of about HaloThickness pixels at any
	// zoom. Polylines paint below every layer's markers, so the alert color stays visible around other layers' pawn icons.
	constexpr double HaloWorldRadius = 2.0;
	constexpr int32 HaloSegments = 8;
	constexpr float HaloThickness = 16.0f;
	constexpr float SelectionThickness = 24.0f;

	TSharedPtr<const TraceServices::IAnalysisSession> GetCurrentSession()
	{
		return FModuleManager::LoadModuleChecked<IUnrealInsightsModule>("TraceInsights").GetAnalysisSession();
	}

	enum class EMarkerKind : uint8
	{
		Agent = 1,
		Noise = 2,
		Group = 3
	};

	uint64 MakeMarkerId(EMarkerKind Kind, uint32 Index)
	{
		return (static_cast<uint64>(Kind) << 56) | Index;
	}

	EMarkerKind GetMarkerKind(uint64 MarkerId)
	{
		return static_cast<EMarkerKind>(MarkerId >> 56);
	}

	uint32 GetMarkerIndex(uint64 MarkerId)
	{
		return static_cast<uint32>(MarkerId & 0xFFFFFFFFull);
	}

	FVector2D To2D(const FVector& Location)
	{
		return FVector2D(Location.X, Location.Y);
	}

	FLinearColor WithAlpha(const FLinearColor& Color, float Alpha)
	{
		FLinearColor Result = Color;
		Result.A = Alpha;
		return Result;
	}

	/** Agents with no alert level change yet are drawn as the lowest level. */
	FLinearColor GetAgentColor(const FAIAwarenessTimeline& Timeline, uint64 AgentId, double Time)
	{
		const FAIAwarenessAlertLevelRecord* AlertLevel = Timeline.FindAlertLevelAt(AgentId, Time);
		return AlertLevel ? Colors::GetAlertLevelColor(Timeline, AlertLevel->NewLevel) : Colors::GetAlertLevelColorByOrder(0);
	}
}

void FAIAwarenessSpatialPlotViewExtender::OnBeginSession(const TraceServices::IAnalysisSession& InAnalysisSession)
{
	AnalysisSession = &InAnalysisSession;
	// The Plot View begins the module's current session; keep a weak reference to it for callers outside the Plot View.
	const TSharedPtr<const TraceServices::IAnalysisSession> CurrentSession = UE::AIAwarenessInsights::Private::GetCurrentSession();
	WeakAnalysisSession = CurrentSession.Get() == &InAnalysisSession ? CurrentSession : nullptr;
	Provider = ReadAIAwarenessProvider(InAnalysisSession);
	ObjectTrackingProvider = ReadObjectTrackingProvider(InAnalysisSession);
	CachedCurrentTraceTime = 0.0;
	if (Selection)
	{
		Selection->SetSelectedAgent(0);
	}
	AgentIds.Reset();
	GroupIds.Reset();
	AgentListSerial = MAX_uint32;
	ObjectWorlds.Reset();
	ObjectWorldsSerial = MAX_uint32;
	Locations.Reset();
}

void FAIAwarenessSpatialPlotViewExtender::OnEndSession()
{
	AnalysisSession = nullptr;
	WeakAnalysisSession.Reset();
	Provider = nullptr;
	ObjectTrackingProvider = nullptr;
	AgentIds.Reset();
	GroupIds.Reset();
	ObjectWorlds.Reset();
	Locations.Reset();
}

FName FAIAwarenessSpatialPlotViewExtender::GetLayerName() const
{
	return FName("AIAwareness");
}

FText FAIAwarenessSpatialPlotViewExtender::GetLayerDisplayName() const
{
	return LOCTEXT("LayerDisplayName", "AI Awareness");
}

TSharedPtr<const TraceServices::IAnalysisSession> FAIAwarenessSpatialPlotViewExtender::PinSession() const
{
	// Alive is not enough: something else (e.g. an async query) can keep a replaced session alive.
	TSharedPtr<const TraceServices::IAnalysisSession> Session = WeakAnalysisSession.Pin();
	return Session && Session == UE::AIAwarenessInsights::Private::GetCurrentSession() ? Session : nullptr;
}

const FAIAwarenessTimeline* FAIAwarenessSpatialPlotViewExtender::GetTimeline() const
{
	return Provider ? &Provider->GetTimeline() : nullptr;
}

void FAIAwarenessSpatialPlotViewExtender::RefreshCaches(const FAIAwarenessTimeline& Timeline) const
{
	const bool bAgentsChanged = Timeline.GetChangeSerial() != AgentListSerial;
	if (bAgentsChanged)
	{
		AgentListSerial = Timeline.GetChangeSerial();
		AgentIds.Reset();
		GroupIds.Reset();
		Timeline.EnumerateAgents([this, &Timeline](const FAIAwarenessAgentInfo& Agent)
		{
			// Players and other noise instigators are registered as agents too; only NPCs have awareness state to draw.
			if (Timeline.IsAwarenessAgent(Agent.AgentId))
			{
				AgentIds.Add(Agent.AgentId);
			}
		});
		AgentIds.Sort();
		Timeline.EnumerateGroups([this](uint64 GroupId) { GroupIds.Add(GroupId); });
	}

	const uint32 ObjectSerial = ObjectTrackingProvider ? ObjectTrackingProvider->GetChangeSerial() : 0;
	const bool bObjectsChanged = bAgentsChanged || ObjectSerial != ObjectWorldsSerial;
	if (bObjectsChanged)
	{
		ObjectWorldsSerial = ObjectSerial;
		ObjectWorlds.Reset();
		if (ObjectTrackingProvider)
		{
			TSet<uint64> DrawnIds;
			DrawnIds.Append(AgentIds);
			DrawnIds.Append(GroupIds);
			ObjectTrackingProvider->EnumerateWorlds([this, &DrawnIds](const FObjectTrackingWorldInfo& World)
			{
				const uint64 WorldId = World.WorldId;
				ObjectTrackingProvider->EnumerateObjects(WorldId, [this, &DrawnIds, WorldId](const FTrackedObjectInfo& Object)
				{
					if (DrawnIds.Contains(Object.Id))
					{
						ObjectWorlds.Add(Object.Id, WorldId);
					}
				});
			});
		}
	}

	if (bObjectsChanged || LocationsTime != CachedCurrentTraceTime)
	{
		LocationsTime = CachedCurrentTraceTime;
		Locations.Reset();
	}
}

TOptional<FVector> FAIAwarenessSpatialPlotViewExtender::GetAgentLocation(const FAIAwarenessTimeline& Timeline, uint64 AgentId) const
{
	if (const TOptional<FVector>* Cached = Locations.Find(AgentId))
	{
		return *Cached;
	}

	const double Time = CachedCurrentTraceTime;
	TOptional<FVector> Location;
	bool bUseAlertLevelLocation = true;
	const uint64* WorldId = ObjectTrackingProvider ? ObjectWorlds.Find(AgentId) : nullptr;
	if (ObjectTrackingProvider && WorldId)
	{
		// The last position sampled at or before Time; unset until ObjectTracking's first sample of this agent.
		const TOptional<FVector> Sampled = ObjectTrackingProvider->GetObjectLocationAtTime(*WorldId, AgentId, Time);
		if (Sampled.IsSet())
		{
			// Sampled before, so ObjectTracking knows whether the agent is still alive.
			bUseAlertLevelLocation = false;
			if (ObjectTrackingProvider->ReadObjectAtTime(*WorldId, AgentId, Time, [](const FTrackedObjectInfo&) {}))
			{
				Location = Sampled;
			}
		}
	}
	// Not tracked, or not sampled yet: use the alert-level location.
	if (bUseAlertLevelLocation)
	{
		if (const FAIAwarenessAlertLevelRecord* AlertLevel = Timeline.FindAlertLevelAt(AgentId, Time))
		{
			Location = AlertLevel->Location;
		}
	}
	Locations.Add(AgentId, Location);
	return Location;
}

float FAIAwarenessSpatialPlotViewExtender::GetFadeAlpha(double EventTime) const
{
	const double Age = CachedCurrentTraceTime - EventTime;
	return FMath::Clamp(1.0f - static_cast<float>(Age / LingerSeconds), 0.15f, 1.0f);
}

void FAIAwarenessSpatialPlotViewExtender::EnumerateMarkers(TFunctionRef<void(const UE::Insights::SpatialProfiler::FSpatialPlotMarker&)> InCallback)
{
	using namespace UE::AIAwarenessInsights;
	using namespace UE::AIAwarenessInsights::Private;

	if (!AnalysisSession || !Provider)
	{
		return;
	}

	TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);
	const FAIAwarenessTimeline& Timeline = Provider->GetTimeline();
	const double Now = CachedCurrentTraceTime;
	RefreshCaches(Timeline);

	for (int32 Index = 0; Index < AgentIds.Num(); ++Index)
	{
		const uint64 AgentId = AgentIds[Index];
		const TOptional<FVector> Location = GetAgentLocation(Timeline, AgentId);
		if (!Location.IsSet())
		{
			continue;
		}

		UE::Insights::SpatialProfiler::FSpatialPlotMarker Marker;
		Marker.Id = MakeMarkerId(EMarkerKind::Agent, Index);
		Marker.Position = To2D(Location.GetValue());
		Marker.Color = GetAgentColor(Timeline, AgentId, Now);
		Marker.Label = FText::FromString(Timeline.GetAgentDisplayName(AgentId));
		InCallback(Marker);
	}

	if (IsCategoryVisible(NameDomains::SharingCategory))
	{
		for (int32 Index = 0; Index < GroupIds.Num(); ++Index)
		{
			const TOptional<FVector> Location = GetAgentLocation(Timeline, GroupIds[Index]);
			if (!Location.IsSet())
			{
				continue;
			}
			UE::Insights::SpatialProfiler::FSpatialPlotMarker Marker;
			Marker.Id = MakeMarkerId(EMarkerKind::Group, Index);
			Marker.Position = To2D(Location.GetValue());
			Marker.Color = Colors::Shared;
			Marker.Label = FText::FromString(SharingText::GetGroupLabel(Timeline, GroupIds[Index]));
			InCallback(Marker);
		}
	}

	const TArray<FAIAwarenessNoiseRecord>& Noises = Timeline.GetNoises();
	Timeline.EnumerateNoisesInRange(Now - LingerSeconds, Now, [this, &Timeline, &Noises, &InCallback](const FAIAwarenessNoiseRecord& Noise)
	{
		if (!IsNoiseShown(Timeline, Noise))
		{
			return;
		}
		UE::Insights::SpatialProfiler::FSpatialPlotMarker Marker;
		Marker.Id = MakeMarkerId(EMarkerKind::Noise, static_cast<uint32>(&Noise - Noises.GetData()));
		Marker.Position = To2D(Noise.Location);
		Marker.Color = WithAlpha(Noise.HeardCount > 0 ? Colors::Heard : Colors::Unheard, GetFadeAlpha(Noise.Time));
		Marker.Label = FText::FromString(Noise.Tag.IsEmpty() ? TEXT("Noise") : Noise.Tag);
		InCallback(Marker);
	});
}

void FAIAwarenessSpatialPlotViewExtender::EnumeratePolylines(TFunctionRef<void(const UE::Insights::SpatialProfiler::FSpatialPlotPolyline&)> InCallback)
{
	using namespace UE::AIAwarenessInsights;
	using namespace UE::AIAwarenessInsights::Private;

	if (!AnalysisSession || !Provider)
	{
		return;
	}

	TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);
	const FAIAwarenessTimeline& Timeline = Provider->GetTimeline();
	const double Now = CachedCurrentTraceTime;
	RefreshCaches(Timeline);
	uint64 NextId = 1;

	auto EmitPolyline = [&InCallback, &NextId](TArray<FVector2D>&& Points, const FLinearColor& Color, float Thickness)
	{
		UE::Insights::SpatialProfiler::FSpatialPlotPolyline Polyline;
		Polyline.Id = NextId++;
		Polyline.Points = MoveTemp(Points);
		Polyline.Color = Color;
		Polyline.Thickness = Thickness;
		InCallback(Polyline);
	};

	auto EmitLine = [&EmitPolyline](TArray<FVector2D>&& Points, const FLinearColor& Color, bool bDashed)
	{
		if (!bDashed)
		{
			EmitPolyline(MoveTemp(Points), Color, SolidThickness);
			return;
		}
		// Circles get a dash on every other segment.
		const int32 DashCount = Points.Num() > 2 ? (Points.Num() - 1) / 2 : LineDashCount;
		ForEachDash(Points, DashCount, 0.5, [&EmitPolyline, &Color](TArray<FVector2D>&& Dash)
		{
			EmitPolyline(MoveTemp(Dash), Color, DashedThickness);
		});
	};

	// The selection ring is a wider white disc drawn before the halos, so it shows as a white border around the selected NPC.
	if (const uint64 SelectedAgentId = Selection ? Selection->GetSelectedAgent() : 0)
	{
		if (const TOptional<FVector> SelectedLocation = GetAgentLocation(Timeline, SelectedAgentId))
		{
			EmitPolyline(MakeCirclePoints(To2D(SelectedLocation.GetValue()), HaloWorldRadius, HaloSegments), FLinearColor::White, SelectionThickness);
		}
	}

	for (const uint64 AgentId : AgentIds)
	{
		if (const TOptional<FVector> Location = GetAgentLocation(Timeline, AgentId))
		{
			EmitPolyline(MakeCirclePoints(To2D(Location.GetValue()), HaloWorldRadius, HaloSegments), GetAgentColor(Timeline, AgentId, Now), HaloThickness);
		}
	}

	const FAIAwarenessNoiseRecord* MostRecentVisibleNoise = nullptr;
	Timeline.EnumerateNoisesInRange(Now - LingerSeconds, Now, [this, &Timeline, &EmitLine, &MostRecentVisibleNoise](const FAIAwarenessNoiseRecord& Noise)
	{
		if (!IsNoiseShown(Timeline, Noise) || Noise.AudibleRadius <= 0.f)
		{
			return;
		}
		MostRecentVisibleNoise = &Noise;
		const FLinearColor Color = WithAlpha(Noise.HeardCount > 0 ? Colors::Heard : Colors::Unheard, GetFadeAlpha(Noise.Time));
		EmitLine(MakeCirclePoints(To2D(Noise.Location), Noise.AudibleRadius), Color, Noise.bAudibleRadiusIsUpperBound);
	});

	if (bShowPerAgentRanges && MostRecentVisibleNoise && IsCategoryVisible(NameDomains::HearingCategory))
	{
		for (const FAIAwarenessNoiseListenerRecord& Listener : MostRecentVisibleNoise->Listeners)
		{
			if (Listener.EffectiveRange > 0.f)
			{
				const FLinearColor Color = Listener.Result == FAIAwarenessTimeline::NoiseListenerResultHeard ? Colors::Heard : Colors::Unheard;
				EmitPolyline(MakeCirclePoints(To2D(MostRecentVisibleNoise->Location), Listener.EffectiveRange), WithAlpha(Color, 0.6f), 1.0f);
			}
		}
	}

	Timeline.EnumeratePerceivedInRange(Now - LingerSeconds, Now, [this, &Timeline, &EmitLine](const FAIAwarenessPerceivedRecord& Perceived)
	{
		if (!IsStimulusShown(Timeline, Perceived))
		{
			return;
		}
		const TOptional<FVector> ObserverLocation = GetAgentLocation(Timeline, Perceived.ObserverId);
		if (!ObserverLocation.IsSet())
		{
			return;
		}

		const bool bIsHearing = Timeline.GetStimulusCategory(Perceived.Sense) == NameDomains::HearingCategory;
		const FLinearColor Color = !Perceived.bIsGoal ? Colors::IgnoredStimulus : (bIsHearing ? Colors::Heard : Colors::Sight);
		// Ignored stimuli and lost ones (strength 0, e.g. lost line of sight) are dashed.
		const bool bDashed = !Perceived.bIsGoal || (!bIsHearing && Perceived.Strength <= 0.f);
		EmitLine({ To2D(ObserverLocation.GetValue()), To2D(Perceived.StimLocation) }, WithAlpha(Color, GetFadeAlpha(Perceived.Time)), bDashed);
	});

	// Shares go from the sender (an NPC, or the group when it relays what it remembers) to the receiver.
	Timeline.EnumerateSharesInRange(Now - LingerSeconds, Now, [this, &Timeline, &EmitLine](const FAIAwarenessShareRecord& Share)
	{
		if (!IsShareShown(Timeline, Share))
		{
			return;
		}
		const TOptional<FVector> SenderLocation = GetAgentLocation(Timeline, Share.SenderId);
		const TOptional<FVector> ReceiverLocation = GetAgentLocation(Timeline, Share.ReceiverId);
		if (!SenderLocation.IsSet() || !ReceiverLocation.IsSet())
		{
			return;
		}
		const FLinearColor Color = Share.bAccepted ? Colors::Shared : Colors::IgnoredStimulus;
		EmitLine({ To2D(SenderLocation.GetValue()), To2D(ReceiverLocation.GetValue()) }, WithAlpha(Color, GetFadeAlpha(Share.Time)), !Share.bAccepted);
	});

	Timeline.EnumerateGroupThreatsInRange(Now - LingerSeconds, Now, [this, &Timeline, &EmitPolyline](const FAIAwarenessGroupThreatRecord& Report)
	{
		const bool bIsReport = Report.Change == EAIAwarenessGroupThreatChangeKind::ReportedSeeing || Report.Change == EAIAwarenessGroupThreatChangeKind::ReportedLKP;
		if (!bIsReport || !IsGroupThreatShown(Timeline, Report))
		{
			return;
		}
		const TOptional<FVector> ReporterLocation = GetAgentLocation(Timeline, Report.ReporterId);
		const TOptional<FVector> GroupLocation = GetAgentLocation(Timeline, Report.GroupId);
		if (!ReporterLocation.IsSet() || !GroupLocation.IsSet())
		{
			return;
		}

		const TArray<FVector2D> Line = { To2D(ReporterLocation.GetValue()), To2D(GroupLocation.GetValue()) };
		const FLinearColor Color = WithAlpha(Colors::Shared, GetFadeAlpha(Report.Time) * 0.8f);
		ForEachDash(Line, LineDashCount, ReportDotFraction, [&EmitPolyline, &Color](TArray<FVector2D>&& Dot)
		{
			EmitPolyline(MoveTemp(Dot), Color, 1.0f);
		});
	});
}

TOptional<UE::Insights::SpatialProfiler::FSpatialPlotLegend> FAIAwarenessSpatialPlotViewExtender::GetLegend() const
{
	using namespace UE::AIAwarenessInsights;

	if (!AnalysisSession || !Provider)
	{
		return {};
	}

	UE::Insights::SpatialProfiler::FSpatialPlotLegend Legend;
	Legend.Title = LOCTEXT("LegendTitle", "AI Awareness");
	Legend.Type = UE::Insights::SpatialProfiler::ESpatialPlotLegendType::Discrete;

	auto AddEntry = [&Legend](const FLinearColor& Color, const FText& Label)
	{
		UE::Insights::SpatialProfiler::FSpatialPlotLegendEntry Entry;
		Entry.Color = Color;
		Entry.Label = Label;
		Legend.Entries.Add(MoveTemp(Entry));
	};

	AddEntry(Colors::Heard, LOCTEXT("LegendHeardNoise", "Noise heard by an NPC"));
	AddEntry(Colors::Unheard, LOCTEXT("LegendUnheardNoise", "Noise heard by nobody (dashed: no NPC nearby)"));
	AddEntry(Colors::Sight, LOCTEXT("LegendSight", "NPC sees target (dashed: lost sight)"));
	AddEntry(Colors::Shared, LOCTEXT("LegendShared", "Awareness shared, sender to receiver (dotted: reported to group)"));

	TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);
	Provider->GetTimeline().EnumerateNames(NameDomains::AlertLevel, [&AddEntry](uint8 Value, const FString& Name, uint8 Order)
	{
		AddEntry(Colors::GetAlertLevelColorByOrder(Order), FText::FromString(Name));
	});
	return Legend;
}

bool FAIAwarenessSpatialPlotViewExtender::AppendTooltip(FTooltipDrawState& InOutTooltip, const UE::Insights::SpatialProfiler::FSpatialPlotHitTestResult& InHitTestResult) const
{
	using namespace UE::AIAwarenessInsights;
	using namespace UE::AIAwarenessInsights::Private;

	if (!AnalysisSession || !Provider)
	{
		return false;
	}

	TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);
	const FAIAwarenessTimeline& Timeline = Provider->GetTimeline();
	const double Now = CachedCurrentTraceTime;
	bool bAddedContent = false;

	for (const UE::Insights::SpatialProfiler::FSpatialPlotMarker& Marker : InHitTestResult.Markers)
	{
		const uint32 Index = GetMarkerIndex(Marker.Id);
		switch (GetMarkerKind(Marker.Id))
		{
		case EMarkerKind::Agent:
		{
			if (!AgentIds.IsValidIndex(Index))
			{
				break;
			}
			const uint64 AgentId = AgentIds[Index];
			InOutTooltip.AddTitle(Timeline.GetAgentDisplayName(AgentId));
			if (const FAIAwarenessAgentInfo* Agent = Timeline.FindAgent(AgentId))
			{
				InOutTooltip.AddNameValueTextLine(TEXT("Class"), Agent->ClassName);
				InOutTooltip.AddNameValueTextLine(TEXT("Model"), Agent->Model);
			}
			const FAIAwarenessAlertLevelRecord* AlertLevel = Timeline.FindAlertLevelAt(AgentId, Now);
			InOutTooltip.AddNameValueTextLine(TEXT("Alert level"), AlertLevel ? Timeline.GetName(NameDomains::AlertLevel, AlertLevel->NewLevel) : TEXT("(no change recorded)"));
			const TOptional<float> Meter = Timeline.GetMeterAt(AgentId, Now);
			if (Meter.IsSet())
			{
				InOutTooltip.AddNameValueTextLine(TEXT("Alertness meter"), FString::Printf(TEXT("%.2f"), Meter.GetValue()));
			}
			const FAIAwarenessShareRecord* LastShare = nullptr;
			Timeline.EnumerateAgentSharesReceived(AgentId, [Now, &LastShare](const FAIAwarenessShareRecord& Share)
			{
				if (Share.bAccepted && Share.Time <= Now)
				{
					LastShare = &Share;
				}
			});
			if (LastShare)
			{
				InOutTooltip.AddNameValueTextLine(TEXT("Last shared to it"), FString::Printf(TEXT("%s from %s (t=%.2f)"), *Timeline.GetAgentDisplayName(LastShare->TargetId),
					*SharingText::DescribeShareSource(Timeline, *LastShare), LastShare->Time));
			}
			InOutTooltip.AddTextLine(TEXT("Right-click: select in the AI Awareness panel"), FLinearColor(0.6f, 0.6f, 0.6f));
			bAddedContent = true;
			break;
		}

		case EMarkerKind::Group:
		{
			if (!GroupIds.IsValidIndex(Index))
			{
				break;
			}
			const uint64 GroupId = GroupIds[Index];
			InOutTooltip.AddTitle(SharingText::GetGroupLabel(Timeline, GroupId));
			const TArray<FAIAwarenessGroupMemory> Memory = Timeline.GetGroupMemoryAt(GroupId, Now);
			if (Memory.IsEmpty())
			{
				InOutTooltip.AddTextLine(TEXT("Remembers no threats"), FLinearColor(0.6f, 0.6f, 0.6f));
			}
			for (const FAIAwarenessGroupMemory& Entry : Memory)
			{
				const FString Reporters = Entry.Reporters.IsEmpty() ? FString(TEXT("before the trace")) : SharingText::JoinAgentNames(Timeline, Entry.Reporters);
				const FString State = Entry.SeeingReporters.IsEmpty() ? FString(TEXT("last known position"))
					: FString::Printf(TEXT("seen by %s"), *SharingText::JoinAgentNames(Timeline, Entry.SeeingReporters));
				InOutTooltip.AddNameValueTextLine(Timeline.GetAgentDisplayName(Entry.TargetId), FString::Printf(TEXT("%s; reported by %s"), *State, *Reporters));
			}
			bAddedContent = true;
			break;
		}

		case EMarkerKind::Noise:
		{
			const TArray<FAIAwarenessNoiseRecord>& Noises = Timeline.GetNoises();
			if (!Noises.IsValidIndex(Index))
			{
				break;
			}
			const FAIAwarenessNoiseRecord& Noise = Noises[Index];
			InOutTooltip.AddTitle(FString::Printf(TEXT("Noise: %s"), Noise.Tag.IsEmpty() ? TEXT("(no tag)") : *Noise.Tag));
			InOutTooltip.AddNameValueTextLine(TEXT("Instigator"), Timeline.GetAgentDisplayName(Noise.InstigatorId));
			InOutTooltip.AddNameValueTextLine(TEXT("Loudness"), FString::Printf(TEXT("%.2f"), Noise.Loudness));
			InOutTooltip.AddNameValueTextLine(TEXT("Event max range"), Noise.EventMaxRange > 0.f ? FString::Printf(TEXT("%.0f"), Noise.EventMaxRange) : TEXT("unlimited"));
			InOutTooltip.AddNameValueTextLine(TEXT("Audible radius"), FString::Printf(TEXT("%.0f%s"), Noise.AudibleRadius, Noise.bAudibleRadiusIsUpperBound ? TEXT(" (upper bound, no NPC nearby)") : TEXT("")));
			InOutTooltip.AddNameValueTextLine(TEXT("Heard by"), FString::Printf(TEXT("%d NPC(s)"), Noise.HeardCount));
			for (const FAIAwarenessNoiseListenerRecord& Listener : Noise.Listeners)
			{
				InOutTooltip.AddNameValueTextLine(Timeline.GetAgentDisplayName(Listener.ListenerId),
					FString::Printf(TEXT("%s (dist %.0f / range %.0f)"), *Timeline.GetName(NameDomains::NoiseListenerResult, Listener.Result), Listener.Distance, Listener.EffectiveRange));
			}
			bAddedContent = true;
			break;
		}

		default:
			break;
		}
	}

	return bAddedContent;
}

void FAIAwarenessSpatialPlotViewExtender::Tick(const UE::Insights::SpatialProfiler::FSpatialPlotViewExtenderTickParams& InTickParams)
{
	// The view rebuilds its draw state whenever the trace time changes, so tracking the time is enough.
	CachedCurrentTraceTime = InTickParams.CurrentTraceTime;
}

uint32 FAIAwarenessSpatialPlotViewExtender::GetChangeSerial() const
{
	uint32 ChangeSerial = FilterChangeSerial + (ViewFilter ? ViewFilter->GetChangeSerial() : 0) + (Selection ? Selection->GetChangeSerial() : 0);
	if (Provider && AnalysisSession)
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);
		ChangeSerial += Provider->GetTimeline().GetChangeSerial();
		if (ObjectTrackingProvider)
		{
			ChangeSerial += ObjectTrackingProvider->GetChangeSerial();
		}
	}
	return ChangeSerial;
}

bool FAIAwarenessSpatialPlotViewExtender::HasDataForSession(const TraceServices::IAnalysisSession& InAnalysisSession) const
{
	TraceServices::FAnalysisSessionReadScope SessionReadScope(InAnalysisSession);
	if (const FAIAwarenessProvider* SessionProvider = ReadAIAwarenessProvider(InAnalysisSession))
	{
		return SessionProvider->GetTimeline().GetChangeSerial() > 0;
	}
	return false;
}

bool FAIAwarenessSpatialPlotViewExtender::HasControlPanel() const
{
	return true;
}

TSharedPtr<SWidget> FAIAwarenessSpatialPlotViewExtender::CreateControlPanel()
{
	return SNew(SAIAwarenessControlPanel, *this);
}

void FAIAwarenessSpatialPlotViewExtender::SetLingerSeconds(float InSeconds)
{
	LingerSeconds = FMath::Clamp(InSeconds, 0.5f, 10.0f);
	++FilterChangeSerial;
}

void FAIAwarenessSpatialPlotViewExtender::SetShowPerAgentRanges(bool bInShow)
{
	bShowPerAgentRanges = bInShow;
	++FilterChangeSerial;
}

bool FAIAwarenessSpatialPlotViewExtender::IsCategoryVisible(const FString& Category) const
{
	return !ViewFilter || ViewFilter->IsCategoryVisible(Category);
}

bool FAIAwarenessSpatialPlotViewExtender::IsStimulusShown(const FAIAwarenessTimeline& Timeline, const FAIAwarenessPerceivedRecord& Perceived) const
{
	return ViewFilter ? ViewFilter->IsStimulusVisible(Timeline, Perceived) : Perceived.bSensed;
}

bool FAIAwarenessSpatialPlotViewExtender::IsNoiseShown(const FAIAwarenessTimeline& Timeline, const FAIAwarenessNoiseRecord& Noise) const
{
	return !ViewFilter || ViewFilter->IsNoiseVisible(Timeline, Noise);
}

bool FAIAwarenessSpatialPlotViewExtender::IsShareShown(const FAIAwarenessTimeline& Timeline, const FAIAwarenessShareRecord& Share) const
{
	return ViewFilter ? ViewFilter->IsShareVisible(Timeline, Share) : Share.bAccepted;
}

bool FAIAwarenessSpatialPlotViewExtender::IsGroupThreatShown(const FAIAwarenessTimeline& Timeline, const FAIAwarenessGroupThreatRecord& Change) const
{
	return !ViewFilter || ViewFilter->IsGroupThreatVisible(Timeline, Change);
}

bool FAIAwarenessSpatialPlotViewExtender::ExtendContextMenu(FMenuBuilder& InOutMenuBuilder, const UE::Insights::SpatialProfiler::FSpatialPlotHitTestResult& InHitTestResult) const
{
	using namespace UE::AIAwarenessInsights::Private;

	if (!AnalysisSession || !Provider)
	{
		return false;
	}

	TArray<TPair<uint64, FString>> HitAgents;
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*AnalysisSession);
		const FAIAwarenessTimeline& Timeline = Provider->GetTimeline();
		for (const UE::Insights::SpatialProfiler::FSpatialPlotMarker& Marker : InHitTestResult.Markers)
		{
			const uint32 Index = GetMarkerIndex(Marker.Id);
			if (GetMarkerKind(Marker.Id) == EMarkerKind::Agent && AgentIds.IsValidIndex(Index))
			{
				HitAgents.Emplace(AgentIds[Index], Timeline.GetAgentDisplayName(AgentIds[Index]));
			}
		}
	}

	if (!Selection || (HitAgents.IsEmpty() && Selection->GetSelectedAgent() == 0))
	{
		return false;
	}

	// The menu outlives this call; the selection is owned by the module, so capturing it is safe.
	FAIAwarenessSelection* SharedSelection = Selection;
	InOutMenuBuilder.BeginSection(NAME_None, LOCTEXT("ContextMenuSection", "AI Awareness"));
	for (const TPair<uint64, FString>& HitAgent : HitAgents)
	{
		const uint64 AgentId = HitAgent.Key;
		InOutMenuBuilder.AddMenuEntry(
			FText::Format(LOCTEXT("SelectAgent", "Select {0} in AI Awareness panel"), FText::FromString(HitAgent.Value)),
			LOCTEXT("SelectAgentTooltip", "Shows this NPC's event history in the AI Awareness panel and highlights it on the map."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([SharedSelection, AgentId]() { SharedSelection->SetSelectedAgent(AgentId); })));
	}
	if (SharedSelection->GetSelectedAgent() != 0)
	{
		InOutMenuBuilder.AddMenuEntry(
			LOCTEXT("ClearSelection", "Clear AI Awareness selection"),
			LOCTEXT("ClearSelectionTooltip", "Removes the highlight from the selected NPC."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateLambda([SharedSelection]() { SharedSelection->SetSelectedAgent(0); })));
	}
	InOutMenuBuilder.EndSection();
	return true;
}

bool FAIAwarenessSpatialPlotViewExtender::JumpToTime(double Time)
{
	return TimingViewExtender && TimingViewExtender->JumpSpatialViewTo(Time);
}

bool FAIAwarenessSpatialPlotViewExtender::JumpToFirstAwarenessEvent()
{
	// Called from the control panel, which can outlive the Plot View.
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = PinSession();
	if (!Session || !Provider)
	{
		return false;
	}

	TOptional<double> Time;
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session);
		Time = Provider->GetTimeline().GetFirstAwarenessEventTime();
	}
	return Time.IsSet() && JumpToTime(Time.GetValue());
}

#undef LOCTEXT_NAMESPACE
