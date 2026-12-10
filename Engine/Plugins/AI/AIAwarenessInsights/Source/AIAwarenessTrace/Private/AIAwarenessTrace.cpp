// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIAwarenessTrace.h"

#if UE_TRACE_AI_AWARENESS_ENABLED

#include "AIAwarenessTraceChannel.h"
#include "HAL/PlatformTime.h"
#include "Trace/Trace.inl"

UE_TRACE_EVENT_BEGIN(AIAwareness, NameTable, NoSync|Important)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, Domain)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, Name)
	UE_TRACE_EVENT_FIELD(uint8, Value)
	UE_TRACE_EVENT_FIELD(uint8, Order)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(AIAwareness, Agent, NoSync|Important)
	UE_TRACE_EVENT_FIELD(uint64, AgentId)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, Name)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, ClassName)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, Model)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, Kind)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(AIAwareness, Noise)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(uint64, InstigatorId)
	UE_TRACE_EVENT_FIELD(double[], Location)
	UE_TRACE_EVENT_FIELD(uint32, NoiseId)
	UE_TRACE_EVENT_FIELD(float, Loudness)
	UE_TRACE_EVENT_FIELD(float, EventMaxRange)
	UE_TRACE_EVENT_FIELD(float, AudibleRadius)
	UE_TRACE_EVENT_FIELD(uint16, HeardCount)
	UE_TRACE_EVENT_FIELD(uint8, bAudibleRadiusIsUpperBound)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, Tag)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(AIAwareness, NoiseListener)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(uint64, ListenerId)
	UE_TRACE_EVENT_FIELD(uint32, NoiseId)
	UE_TRACE_EVENT_FIELD(float, Distance)
	UE_TRACE_EVENT_FIELD(float, EffectiveRange)
	UE_TRACE_EVENT_FIELD(uint8, Result)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(AIAwareness, Perceived)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(uint64, ObserverId)
	UE_TRACE_EVENT_FIELD(uint64, SourceId)
	UE_TRACE_EVENT_FIELD(double[], StimLocation)
	UE_TRACE_EVENT_FIELD(float, Strength)
	UE_TRACE_EVENT_FIELD(uint8, Sense)
	UE_TRACE_EVENT_FIELD(uint8, bSensed)
	UE_TRACE_EVENT_FIELD(uint8, bIsGoal)
	UE_TRACE_EVENT_FIELD(UE::Trace::WideString, Tag)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(AIAwareness, PerceptionStateChanged)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(uint64, ObserverId)
	UE_TRACE_EVENT_FIELD(uint64, TargetId)
	UE_TRACE_EVENT_FIELD(uint8, Cause)
	UE_TRACE_EVENT_FIELD(uint8, OldState)
	UE_TRACE_EVENT_FIELD(uint8, NewState)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(AIAwareness, GoalChanged)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(uint64, ObserverId)
	UE_TRACE_EVENT_FIELD(uint64, NewGoalId)
	UE_TRACE_EVENT_FIELD(uint8, bPropagated)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(AIAwareness, AlertnessMeterChanged)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(uint64, ObserverId)
	UE_TRACE_EVENT_FIELD(float, OldValue)
	UE_TRACE_EVENT_FIELD(float, NewValue)
	UE_TRACE_EVENT_FIELD(float, ThresholdSuspicious)
	UE_TRACE_EVENT_FIELD(float, ThresholdThreatened)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(AIAwareness, AlertLevelChanged)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(uint64, ObserverId)
	UE_TRACE_EVENT_FIELD(uint64, CurrentTargetId)
	UE_TRACE_EVENT_FIELD(double[], Location)
	UE_TRACE_EVENT_FIELD(uint8, OldLevel)
	UE_TRACE_EVENT_FIELD(uint8, NewLevel)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(AIAwareness, AwarenessShared)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(uint64, SenderId)
	UE_TRACE_EVENT_FIELD(uint64, GroupId)
	UE_TRACE_EVENT_FIELD(uint64, ReceiverId)
	UE_TRACE_EVENT_FIELD(uint64, TargetId)
	UE_TRACE_EVENT_FIELD(double[], Location)
	UE_TRACE_EVENT_FIELD(uint8, Mechanism)
	UE_TRACE_EVENT_FIELD(uint8, Result)
	UE_TRACE_EVENT_FIELD(uint8, bAccepted)
	UE_TRACE_EVENT_FIELD(uint32, FanOutId)
UE_TRACE_EVENT_END()

UE_TRACE_EVENT_BEGIN(AIAwareness, GroupThreatChanged)
	UE_TRACE_EVENT_FIELD(uint64, Cycle)
	UE_TRACE_EVENT_FIELD(uint64, GroupId)
	UE_TRACE_EVENT_FIELD(uint64, ReporterId)
	UE_TRACE_EVENT_FIELD(uint64, TargetId)
	UE_TRACE_EVENT_FIELD(double[], Location)
	UE_TRACE_EVENT_FIELD(uint8, Change)
UE_TRACE_EVENT_END()

bool FAIAwarenessTrace::IsTracing()
{
	return UE_TRACE_CHANNELEXPR_IS_ENABLED(AIAwarenessChannel);
}

uint32 FAIAwarenessTrace::AllocateNoiseId()
{
	// Game thread only, so a plain counter is enough. Starts at 1 so 0 can mean "no noise".
	static uint32 NextNoiseId = 1;
	return NextNoiseId++;
}

void FAIAwarenessTrace::TraceNameTableEntry(FStringView Domain, uint8 Value, FStringView Name, uint8 Order)
{
	UE_TRACE_LOG(AIAwareness, NameTable, AIAwarenessChannel, (Domain.Len() + Name.Len()) * sizeof(TCHAR))
		<< NameTable.Domain(Domain.GetData(), Domain.Len())
		<< NameTable.Name(Name.GetData(), Name.Len())
		<< NameTable.Value(Value)
		<< NameTable.Order(Order);
}

void FAIAwarenessTrace::TraceAgent(const FAIAwarenessTraceAgent& InAgent)
{
	UE_TRACE_LOG(AIAwareness, Agent, AIAwarenessChannel, (InAgent.Name.Len() + InAgent.ClassName.Len() + InAgent.Model.Len() + InAgent.Kind.Len()) * sizeof(TCHAR))
		<< Agent.AgentId(InAgent.AgentId)
		<< Agent.Name(InAgent.Name.GetData(), InAgent.Name.Len())
		<< Agent.ClassName(InAgent.ClassName.GetData(), InAgent.ClassName.Len())
		<< Agent.Model(InAgent.Model.GetData(), InAgent.Model.Len())
		<< Agent.Kind(InAgent.Kind.GetData(), InAgent.Kind.Len());
}

void FAIAwarenessTrace::TraceNoise(const FAIAwarenessTraceNoise& InNoise)
{
	const double Location[3] = { InNoise.Location.X, InNoise.Location.Y, InNoise.Location.Z };
	UE_TRACE_LOG(AIAwareness, Noise, AIAwarenessChannel)
		<< Noise.Cycle(FPlatformTime::Cycles64())
		<< Noise.InstigatorId(InNoise.InstigatorId)
		<< Noise.Location(Location, 3)
		<< Noise.NoiseId(InNoise.NoiseId)
		<< Noise.Loudness(InNoise.Loudness)
		<< Noise.EventMaxRange(InNoise.EventMaxRange)
		<< Noise.AudibleRadius(InNoise.AudibleRadius)
		<< Noise.HeardCount(InNoise.HeardCount)
		<< Noise.bAudibleRadiusIsUpperBound(InNoise.bAudibleRadiusIsUpperBound ? 1 : 0)
		<< Noise.Tag(InNoise.Tag.GetData(), InNoise.Tag.Len());
}

void FAIAwarenessTrace::TraceNoiseListener(const FAIAwarenessTraceNoiseListener& InListener)
{
	UE_TRACE_LOG(AIAwareness, NoiseListener, AIAwarenessChannel)
		<< NoiseListener.Cycle(FPlatformTime::Cycles64())
		<< NoiseListener.ListenerId(InListener.ListenerId)
		<< NoiseListener.NoiseId(InListener.NoiseId)
		<< NoiseListener.Distance(InListener.Distance)
		<< NoiseListener.EffectiveRange(InListener.EffectiveRange)
		<< NoiseListener.Result(InListener.Result);
}

void FAIAwarenessTrace::TracePerceived(const FAIAwarenessTracePerceived& InPerceived)
{
	const double StimLocation[3] = { InPerceived.StimLocation.X, InPerceived.StimLocation.Y, InPerceived.StimLocation.Z };
	UE_TRACE_LOG(AIAwareness, Perceived, AIAwarenessChannel)
		<< Perceived.Cycle(FPlatformTime::Cycles64())
		<< Perceived.ObserverId(InPerceived.ObserverId)
		<< Perceived.SourceId(InPerceived.SourceId)
		<< Perceived.StimLocation(StimLocation, 3)
		<< Perceived.Strength(InPerceived.Strength)
		<< Perceived.Sense(InPerceived.Sense)
		<< Perceived.bSensed(InPerceived.bSensed ? 1 : 0)
		<< Perceived.bIsGoal(InPerceived.bIsGoal ? 1 : 0)
		<< Perceived.Tag(InPerceived.Tag.GetData(), InPerceived.Tag.Len());
}

void FAIAwarenessTrace::TracePerceptionStateChanged(const FAIAwarenessTracePerceptionState& InChange)
{
	UE_TRACE_LOG(AIAwareness, PerceptionStateChanged, AIAwarenessChannel)
		<< PerceptionStateChanged.Cycle(FPlatformTime::Cycles64())
		<< PerceptionStateChanged.ObserverId(InChange.ObserverId)
		<< PerceptionStateChanged.TargetId(InChange.TargetId)
		<< PerceptionStateChanged.Cause(InChange.Cause)
		<< PerceptionStateChanged.OldState(InChange.OldState)
		<< PerceptionStateChanged.NewState(InChange.NewState);
}

void FAIAwarenessTrace::TraceGoalChanged(const FAIAwarenessTraceGoal& InChange)
{
	UE_TRACE_LOG(AIAwareness, GoalChanged, AIAwarenessChannel)
		<< GoalChanged.Cycle(FPlatformTime::Cycles64())
		<< GoalChanged.ObserverId(InChange.ObserverId)
		<< GoalChanged.NewGoalId(InChange.NewGoalId)
		<< GoalChanged.bPropagated(InChange.bPropagated ? 1 : 0);
}

void FAIAwarenessTrace::TraceAlertnessMeterChanged(const FAIAwarenessTraceMeter& InChange)
{
	UE_TRACE_LOG(AIAwareness, AlertnessMeterChanged, AIAwarenessChannel)
		<< AlertnessMeterChanged.Cycle(FPlatformTime::Cycles64())
		<< AlertnessMeterChanged.ObserverId(InChange.ObserverId)
		<< AlertnessMeterChanged.OldValue(InChange.OldValue)
		<< AlertnessMeterChanged.NewValue(InChange.NewValue)
		<< AlertnessMeterChanged.ThresholdSuspicious(InChange.ThresholdSuspicious)
		<< AlertnessMeterChanged.ThresholdThreatened(InChange.ThresholdThreatened);
}

void FAIAwarenessTrace::TraceAlertLevelChanged(const FAIAwarenessTraceAlertLevel& InChange)
{
	const double Location[3] = { InChange.Location.X, InChange.Location.Y, InChange.Location.Z };
	UE_TRACE_LOG(AIAwareness, AlertLevelChanged, AIAwarenessChannel)
		<< AlertLevelChanged.Cycle(FPlatformTime::Cycles64())
		<< AlertLevelChanged.ObserverId(InChange.ObserverId)
		<< AlertLevelChanged.CurrentTargetId(InChange.CurrentTargetId)
		<< AlertLevelChanged.Location(Location, 3)
		<< AlertLevelChanged.OldLevel(InChange.OldLevel)
		<< AlertLevelChanged.NewLevel(InChange.NewLevel);
}

void FAIAwarenessTrace::TraceAwarenessShared(const FAIAwarenessTraceShare& InShare)
{
	const double Location[3] = { InShare.Location.X, InShare.Location.Y, InShare.Location.Z };
	UE_TRACE_LOG(AIAwareness, AwarenessShared, AIAwarenessChannel)
		<< AwarenessShared.Cycle(FPlatformTime::Cycles64())
		<< AwarenessShared.SenderId(InShare.SenderId)
		<< AwarenessShared.GroupId(InShare.GroupId)
		<< AwarenessShared.ReceiverId(InShare.ReceiverId)
		<< AwarenessShared.TargetId(InShare.TargetId)
		<< AwarenessShared.Location(Location, 3)
		<< AwarenessShared.Mechanism(InShare.Mechanism)
		<< AwarenessShared.Result(InShare.Result)
		<< AwarenessShared.bAccepted(InShare.bAccepted ? 1 : 0)
		<< AwarenessShared.FanOutId(InShare.FanOutId);
}

void FAIAwarenessTrace::TraceGroupThreatChanged(const FAIAwarenessTraceGroupThreat& InChange)
{
	const double Location[3] = { InChange.Location.X, InChange.Location.Y, InChange.Location.Z };
	UE_TRACE_LOG(AIAwareness, GroupThreatChanged, AIAwarenessChannel)
		<< GroupThreatChanged.Cycle(FPlatformTime::Cycles64())
		<< GroupThreatChanged.GroupId(InChange.GroupId)
		<< GroupThreatChanged.ReporterId(InChange.ReporterId)
		<< GroupThreatChanged.TargetId(InChange.TargetId)
		<< GroupThreatChanged.Location(Location, 3)
		<< GroupThreatChanged.Change(static_cast<uint8>(InChange.Change));
}

#endif // UE_TRACE_AI_AWARENESS_ENABLED
