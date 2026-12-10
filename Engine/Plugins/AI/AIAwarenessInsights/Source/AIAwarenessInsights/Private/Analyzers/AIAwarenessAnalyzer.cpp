// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Analyzers/AIAwarenessAnalyzer.h"

#include "AIAwarenessInsightsLog.h"
#include "HAL/LowLevelMemTracker.h"
#include "Model/AIAwarenessProvider.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace
{
	FString ReadString(const UE::Trace::IAnalyzer::FEventData& EventData, const ANSICHAR* FieldName)
	{
		FWideStringView View;
		EventData.GetString(FieldName, View);
		return FString(View);
	}

	/** Returns false when the field does not hold exactly 3 doubles, warning the first time bInOutWarned is false. */
	bool ReadVector(const UE::Trace::IAnalyzer::FEventData& EventData, const ANSICHAR* EventName, const ANSICHAR* FieldName, bool& bInOutWarned, FVector& OutVector)
	{
		// The view has no data when the field's element type is not double.
		const TArrayView<const double> Values = EventData.GetArrayView<double>(FieldName);
		if (Values.Num() != 3 || Values.GetData() == nullptr)
		{
			UE_CLOGF(!bInOutWarned, LogAIAwarenessInsights, Warning, "Malformed %s event: expected 3 values for %s, got %d. Skipping it and any later malformed %s events.", EventName, FieldName, Values.Num(), EventName);
			bInOutWarned = true;
			return false;
		}
		// Trace array data is not aligned for double, so copy it rather than reading through the view.
		double Components[3];
		FMemory::Memcpy(Components, Values.GetData(), sizeof(Components));
		OutVector = FVector(Components[0], Components[1], Components[2]);
		return true;
	}
}

FAIAwarenessAnalyzer::FAIAwarenessAnalyzer(TraceServices::IAnalysisSession& InSession, FAIAwarenessProvider& InProvider)
	: Session(InSession)
	, Provider(InProvider)
{
}

void FAIAwarenessAnalyzer::OnAnalysisBegin(const FOnAnalysisContext& Context)
{
	FInterfaceBuilder& Builder = Context.InterfaceBuilder;

	Builder.RouteEvent(RouteId_NameTable, "AIAwareness", "NameTable");
	Builder.RouteEvent(RouteId_Agent, "AIAwareness", "Agent");
	Builder.RouteEvent(RouteId_Noise, "AIAwareness", "Noise");
	Builder.RouteEvent(RouteId_NoiseListener, "AIAwareness", "NoiseListener");
	Builder.RouteEvent(RouteId_Perceived, "AIAwareness", "Perceived");
	Builder.RouteEvent(RouteId_PerceptionStateChanged, "AIAwareness", "PerceptionStateChanged");
	Builder.RouteEvent(RouteId_GoalChanged, "AIAwareness", "GoalChanged");
	Builder.RouteEvent(RouteId_AlertnessMeterChanged, "AIAwareness", "AlertnessMeterChanged");
	Builder.RouteEvent(RouteId_AlertLevelChanged, "AIAwareness", "AlertLevelChanged");
	Builder.RouteEvent(RouteId_AwarenessShared, "AIAwareness", "AwarenessShared");
	Builder.RouteEvent(RouteId_GroupThreatChanged, "AIAwareness", "GroupThreatChanged");
}

bool FAIAwarenessAnalyzer::OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
{
	LLM_SCOPE_BYNAME(TEXT("Insights/FAIAwarenessAnalyzer"));

	TraceServices::FAnalysisSessionEditScope Scope(Session);
	FAIAwarenessTimeline& Timeline = Provider.EditTimeline();

	const FEventData& EventData = Context.EventData;
	auto ReadTime = [this, &Context, &EventData]()
	{
		const double Time = Context.EventTime.AsSeconds(EventData.GetValue<uint64>("Cycle"));
		Session.UpdateDurationSeconds(Time);
		return Time;
	};

	switch (RouteId)
	{
	case RouteId_NameTable:
	{
		Timeline.AddNameTableEntry(ReadString(EventData, "Domain"), EventData.GetValue<uint8>("Value"), ReadString(EventData, "Name"), EventData.GetValue<uint8>("Order"));
		break;
	}

	case RouteId_Agent:
	{
		FAIAwarenessAgentInfo Agent;
		Agent.AgentId = EventData.GetValue<uint64>("AgentId");
		Agent.Name = ReadString(EventData, "Name");
		Agent.ClassName = ReadString(EventData, "ClassName");
		Agent.Model = ReadString(EventData, "Model");
		Agent.Kind = ReadString(EventData, "Kind");
		Timeline.AddAgent(Agent);
		break;
	}

	case RouteId_Noise:
	{
		FAIAwarenessNoiseRecord Noise;
		if (!ReadVector(EventData, "Noise", "Location", bWarnedMalformedVector[RouteId], Noise.Location))
		{
			break;
		}
		Noise.Time = ReadTime();
		Noise.NoiseId = EventData.GetValue<uint32>("NoiseId");
		Noise.InstigatorId = EventData.GetValue<uint64>("InstigatorId");
		Noise.Loudness = EventData.GetValue<float>("Loudness");
		Noise.EventMaxRange = EventData.GetValue<float>("EventMaxRange");
		Noise.AudibleRadius = EventData.GetValue<float>("AudibleRadius");
		Noise.HeardCount = EventData.GetValue<uint16>("HeardCount");
		Noise.bAudibleRadiusIsUpperBound = EventData.GetValue<uint8>("bAudibleRadiusIsUpperBound") != 0;
		Noise.Tag = ReadString(EventData, "Tag");
		Timeline.AddNoise(Noise);
		break;
	}

	case RouteId_NoiseListener:
	{
		FAIAwarenessNoiseListenerRecord Listener;
		Listener.ListenerId = EventData.GetValue<uint64>("ListenerId");
		Listener.Distance = EventData.GetValue<float>("Distance");
		Listener.EffectiveRange = EventData.GetValue<float>("EffectiveRange");
		Listener.Result = EventData.GetValue<uint8>("Result");
		const uint32 NoiseId = EventData.GetValue<uint32>("NoiseId");
		if (!Timeline.AddNoiseListener(NoiseId, Listener))
		{
			// Expected when the trace starts between a noise and its listeners, but also the symptom of an emitter bug.
			UE_CLOGF(!bWarnedUnknownNoiseId, LogAIAwarenessInsights, Warning, "NoiseListener event for unknown noise %u. Skipping it and any later ones.", NoiseId);
			bWarnedUnknownNoiseId = true;
		}
		break;
	}

	case RouteId_Perceived:
	{
		FAIAwarenessPerceivedRecord Perceived;
		if (!ReadVector(EventData, "Perceived", "StimLocation", bWarnedMalformedVector[RouteId], Perceived.StimLocation))
		{
			break;
		}
		Perceived.Time = ReadTime();
		Perceived.ObserverId = EventData.GetValue<uint64>("ObserverId");
		Perceived.SourceId = EventData.GetValue<uint64>("SourceId");
		Perceived.Strength = EventData.GetValue<float>("Strength");
		Perceived.Sense = EventData.GetValue<uint8>("Sense");
		Perceived.bSensed = EventData.GetValue<uint8>("bSensed") != 0;
		Perceived.bIsGoal = EventData.GetValue<uint8>("bIsGoal") != 0;
		Perceived.Tag = ReadString(EventData, "Tag");
		Timeline.AddPerceived(Perceived);
		break;
	}

	case RouteId_PerceptionStateChanged:
	{
		FAIAwarenessPerceptionStateRecord Record;
		Record.Time = ReadTime();
		Record.ObserverId = EventData.GetValue<uint64>("ObserverId");
		Record.TargetId = EventData.GetValue<uint64>("TargetId");
		Record.Cause = EventData.GetValue<uint8>("Cause");
		Record.OldState = EventData.GetValue<uint8>("OldState");
		Record.NewState = EventData.GetValue<uint8>("NewState");
		Timeline.AddPerceptionState(Record);
		break;
	}

	case RouteId_GoalChanged:
	{
		FAIAwarenessGoalRecord Record;
		Record.Time = ReadTime();
		Record.ObserverId = EventData.GetValue<uint64>("ObserverId");
		Record.NewGoalId = EventData.GetValue<uint64>("NewGoalId");
		Record.bPropagated = EventData.GetValue<uint8>("bPropagated") != 0;
		Timeline.AddGoal(Record);
		break;
	}

	case RouteId_AlertnessMeterChanged:
	{
		FAIAwarenessMeterRecord Record;
		Record.Time = ReadTime();
		Record.ObserverId = EventData.GetValue<uint64>("ObserverId");
		Record.OldValue = EventData.GetValue<float>("OldValue");
		Record.NewValue = EventData.GetValue<float>("NewValue");
		Record.ThresholdSuspicious = EventData.GetValue<float>("ThresholdSuspicious");
		Record.ThresholdThreatened = EventData.GetValue<float>("ThresholdThreatened");
		Timeline.AddMeter(Record);
		break;
	}

	case RouteId_AlertLevelChanged:
	{
		FAIAwarenessAlertLevelRecord Record;
		if (!ReadVector(EventData, "AlertLevelChanged", "Location", bWarnedMalformedVector[RouteId], Record.Location))
		{
			break;
		}
		Record.Time = ReadTime();
		Record.ObserverId = EventData.GetValue<uint64>("ObserverId");
		Record.CurrentTargetId = EventData.GetValue<uint64>("CurrentTargetId");
		Record.OldLevel = EventData.GetValue<uint8>("OldLevel");
		Record.NewLevel = EventData.GetValue<uint8>("NewLevel");
		Timeline.AddAlertLevel(Record);
		break;
	}

	case RouteId_AwarenessShared:
	{
		FAIAwarenessShareRecord Record;
		if (!ReadVector(EventData, "AwarenessShared", "Location", bWarnedMalformedVector[RouteId], Record.Location))
		{
			break;
		}
		Record.Time = ReadTime();
		Record.SenderId = EventData.GetValue<uint64>("SenderId");
		Record.GroupId = EventData.GetValue<uint64>("GroupId");
		Record.ReceiverId = EventData.GetValue<uint64>("ReceiverId");
		Record.TargetId = EventData.GetValue<uint64>("TargetId");
		Record.Mechanism = EventData.GetValue<uint8>("Mechanism");
		Record.Result = EventData.GetValue<uint8>("Result");
		Record.bAccepted = EventData.GetValue<uint8>("bAccepted") != 0;
		Record.FanOutId = EventData.GetValue<uint32>("FanOutId");
		Timeline.AddShare(Record);
		break;
	}

	case RouteId_GroupThreatChanged:
	{
		FAIAwarenessGroupThreatRecord Record;
		if (!ReadVector(EventData, "GroupThreatChanged", "Location", bWarnedMalformedVector[RouteId], Record.Location))
		{
			break;
		}
		const uint8 Change = EventData.GetValue<uint8>("Change");
		if (Change > static_cast<uint8>(EAIAwarenessGroupThreatChangeKind::Forgotten))
		{
			UE_CLOGF(!bWarnedUnknownGroupThreatChange, LogAIAwarenessInsights, Warning, "Unknown GroupThreatChanged change %d. Skipping it and any later unknown changes.", Change);
			bWarnedUnknownGroupThreatChange = true;
			break;
		}
		Record.Time = ReadTime();
		Record.GroupId = EventData.GetValue<uint64>("GroupId");
		Record.ReporterId = EventData.GetValue<uint64>("ReporterId");
		Record.TargetId = EventData.GetValue<uint64>("TargetId");
		Record.Change = static_cast<EAIAwarenessGroupThreatChangeKind>(Change);
		Timeline.AddGroupThreat(Record);
		break;
	}

	default:
		break;
	}

	return true;
}
