// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Model/AIAwarenessTimeline.h"

#include "Algo/BinarySearch.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"

namespace UE::AIAwarenessInsights::Private
{
	/** How long after a noise a hearing stimulus can still be attributed to it. */
	constexpr double CorrelationWindowSeconds = 5.0;
	/** How long after a noise a listener's escalation is attributed to it. */
	constexpr double EscalationWindowSeconds = 1.0;
	constexpr int32 MaxTopEscalatingTags = 5;

	template<typename RecordType>
	int32 FindLastIndexAtOrBefore(const TArray<RecordType>& Records, const TArray<int32>& Indices, double Time)
	{
		// Indices are in time order: the first index whose record is after Time, minus one.
		const int32 UpperBound = Algo::UpperBoundBy(Indices, Time, [&Records](int32 Index) { return Records[Index].Time; });
		return UpperBound > 0 ? Indices[UpperBound - 1] : INDEX_NONE;
	}

	template<typename RecordType>
	void EnumerateIndexed(const TArray<RecordType>& Records, const TMap<uint64, TArray<int32>>& ByAgent, uint64 AgentId, TFunctionRef<void(const RecordType&)> Callback)
	{
		if (const TArray<int32>* Indices = ByAgent.Find(AgentId))
		{
			for (const int32 Index : *Indices)
			{
				Callback(Records[Index]);
			}
		}
	}

	template<typename RecordType>
	void EnumerateInRange(const TArray<RecordType>& Records, double StartTime, double EndTime, TFunctionRef<void(const RecordType&)> Callback)
	{
		const int32 First = Algo::LowerBoundBy(Records, StartTime, [](const RecordType& Record) { return Record.Time; });
		for (int32 Index = First; Index < Records.Num() && Records[Index].Time <= EndTime; ++Index)
		{
			Callback(Records[Index]);
		}
	}

	/** The decimal string of every uint8, so name lookups can return a reference when the name table has no entry. */
	const FString& GetNumberString(uint8 Value)
	{
		static const TArray<FString> Numbers = []()
		{
			TArray<FString> Result;
			Result.Reserve(256);
			for (int32 Number = 0; Number < 256; ++Number)
			{
				Result.Add(LexToString(Number));
			}
			return Result;
		}();
		return Numbers[Value];
	}

	/** Every element of Kinds in Order first, then the rest sorted. */
	void EnumerateInPreferredOrder(const TSet<FString>& Kinds, TConstArrayView<const TCHAR*> Order, TFunctionRef<void(const FString&)> Callback)
	{
		TArray<FString> Rest;
		for (const FString& Kind : Kinds)
		{
			if (!Order.ContainsByPredicate([&Kind](const TCHAR* Preferred) { return Kind == Preferred; }))
			{
				Rest.Add(Kind);
			}
		}
		Rest.Sort();

		for (const TCHAR* Preferred : Order)
		{
			if (Kinds.Contains(Preferred))
			{
				Callback(Preferred);
			}
		}
		for (const FString& Kind : Rest)
		{
			Callback(Kind);
		}
	}
}

void FAIAwarenessTimeline::AddNameTableEntry(const FString& Domain, uint8 Value, const FString& Name, uint8 Order)
{
	NameTables.FindOrAdd(Domain).Add(Value, FNameEntry{ Name, Order });
	++ChangeSerial;
}

const FAIAwarenessTimeline::FNameEntry* FAIAwarenessTimeline::FindNameEntry(const FString& Domain, uint8 Value) const
{
	const TMap<uint8, FNameEntry>* Table = NameTables.Find(Domain);
	return Table ? Table->Find(Value) : nullptr;
}

FString FAIAwarenessTimeline::GetName(const FString& Domain, uint8 Value) const
{
	const FNameEntry* Entry = FindNameEntry(Domain, Value);
	return Entry ? Entry->Name : UE::AIAwarenessInsights::Private::GetNumberString(Value);
}

uint8 FAIAwarenessTimeline::GetOrder(const FString& Domain, uint8 Value) const
{
	const FNameEntry* Entry = FindNameEntry(Domain, Value);
	return Entry ? Entry->Order : Value;
}

void FAIAwarenessTimeline::EnumerateNames(const FString& Domain, TFunctionRef<void(uint8 Value, const FString& Name, uint8 Order)> Callback) const
{
	const TMap<uint8, FNameEntry>* Table = NameTables.Find(Domain);
	if (!Table)
	{
		return;
	}

	TArray<uint8> Values;
	Table->GetKeys(Values);
	Values.Sort([Table](uint8 A, uint8 B)
	{
		const uint8 OrderA = Table->FindChecked(A).Order;
		const uint8 OrderB = Table->FindChecked(B).Order;
		return OrderA != OrderB ? OrderA < OrderB : A < B;
	});
	for (const uint8 Value : Values)
	{
		const FNameEntry& Entry = Table->FindChecked(Value);
		Callback(Value, Entry.Name, Entry.Order);
	}
}

void FAIAwarenessTimeline::AddAgent(const FAIAwarenessAgentInfo& Agent)
{
	Agents.Add(Agent.AgentId, Agent);
	++ChangeSerial;
}

FString FAIAwarenessTimeline::GetAgentDisplayName(uint64 AgentId) const
{
	if (const FAIAwarenessAgentInfo* Agent = Agents.Find(AgentId))
	{
		return Agent->Name;
	}
	return FString::Printf(TEXT("0x%llX"), AgentId);
}

const FAIAwarenessAgentInfo* FAIAwarenessTimeline::FindAgent(uint64 AgentId) const
{
	return Agents.Find(AgentId);
}

void FAIAwarenessTimeline::EnumerateAgents(TFunctionRef<void(const FAIAwarenessAgentInfo&)> Callback) const
{
	for (const TPair<uint64, FAIAwarenessAgentInfo>& Pair : Agents)
	{
		Callback(Pair.Value);
	}
}

void FAIAwarenessTimeline::AddNoise(const FAIAwarenessNoiseRecord& Noise)
{
	NoiseIndexById.Add(Noise.NoiseId, Noises.Add(Noise));
	++ChangeSerial;
}

bool FAIAwarenessTimeline::AddNoiseListener(uint32 NoiseId, const FAIAwarenessNoiseListenerRecord& Listener)
{
	const int32* NoiseIndex = NoiseIndexById.Find(NoiseId);
	if (!NoiseIndex)
	{
		return false;
	}
	Noises[*NoiseIndex].Listeners.Add(Listener);
	++ChangeSerial;
	return true;
}

void FAIAwarenessTimeline::AddPerceived(const FAIAwarenessPerceivedRecord& InPerceived)
{
	FAIAwarenessPerceivedRecord Record = InPerceived;
	Record.NoiseIndex = INDEX_NONE;

	// Only hearing stimuli come from noises, and an expired stimulus (re-broadcast with bSensed == false) is not a new one.
	const bool bCanComeFromNoise = Record.bSensed && GetStimulusCategory(Record.Sense) == UE::AIAwarenessInsights::NameDomains::HearingCategory;
	const int32 LastCandidate = bCanComeFromNoise ? Algo::UpperBoundBy(Noises, Record.Time, [](const FAIAwarenessNoiseRecord& Noise) { return Noise.Time; }) - 1 : INDEX_NONE;
	for (int32 NoiseIndex = LastCandidate; NoiseIndex >= 0; --NoiseIndex)
	{
		const FAIAwarenessNoiseRecord& Noise = Noises[NoiseIndex];
		if (Record.Time - Noise.Time > UE::AIAwarenessInsights::Private::CorrelationWindowSeconds)
		{
			break;
		}

		// The stimulus carries the noise's tag, so a differently tagged noise from the same place is another noise.
		const bool bSameNoise = Noise.InstigatorId == Record.SourceId && Noise.Tag == Record.Tag && Noise.Location.Equals(Record.StimLocation, 1.0);
		if (!bSameNoise)
		{
			continue;
		}
		const bool bObserverHeard = Noise.Listeners.ContainsByPredicate([&Record](const FAIAwarenessNoiseListenerRecord& Listener)
		{
			return Listener.ListenerId == Record.ObserverId && Listener.Result == NoiseListenerResultHeard;
		});
		if (bObserverHeard)
		{
			Record.NoiseIndex = NoiseIndex;
			break;
		}
	}

	PerceivedByAgent.FindOrAdd(Record.ObserverId).Add(Perceived.Add(Record));
	++ChangeSerial;
}

void FAIAwarenessTimeline::AddPerceptionState(const FAIAwarenessPerceptionStateRecord& Record)
{
	PerceptionStatesByAgent.FindOrAdd(Record.ObserverId).Add(PerceptionStates.Add(Record));
	++ChangeSerial;
}

void FAIAwarenessTimeline::AddGoal(const FAIAwarenessGoalRecord& Record)
{
	GoalsByAgent.FindOrAdd(Record.ObserverId).Add(Goals.Add(Record));
	++ChangeSerial;
}

void FAIAwarenessTimeline::AddMeter(const FAIAwarenessMeterRecord& Record)
{
	MetersByAgent.FindOrAdd(Record.ObserverId).Add(Meters.Add(Record));
	++ChangeSerial;
}

void FAIAwarenessTimeline::AddAlertLevel(const FAIAwarenessAlertLevelRecord& Record)
{
	AlertLevelsByAgent.FindOrAdd(Record.ObserverId).Add(AlertLevels.Add(Record));
	++ChangeSerial;
}

void FAIAwarenessTimeline::AddShare(const FAIAwarenessShareRecord& Record)
{
	const int32 Index = Shares.Add(Record);
	SharesByReceiver.FindOrAdd(Record.ReceiverId).Add(Index);
	if (Record.SenderId != 0)
	{
		SharesBySender.FindOrAdd(Record.SenderId).Add(Index);
	}
	if (Record.GroupId != 0)
	{
		SharesByGroup.FindOrAdd(Record.GroupId).Add(Index);
	}
	++ChangeSerial;
}

void FAIAwarenessTimeline::AddGroupThreat(const FAIAwarenessGroupThreatRecord& Record)
{
	const int32 Index = GroupThreats.Add(Record);
	GroupThreatsByGroup.FindOrAdd(Record.GroupId).Add(Index);
	if (Record.ReporterId != 0)
	{
		GroupReportsByReporter.FindOrAdd(Record.ReporterId).Add(Index);
	}
	++ChangeSerial;
}

const FAIAwarenessAlertLevelRecord* FAIAwarenessTimeline::FindAlertLevelAt(uint64 AgentId, double Time) const
{
	if (const TArray<int32>* Indices = AlertLevelsByAgent.Find(AgentId))
	{
		const int32 Index = UE::AIAwarenessInsights::Private::FindLastIndexAtOrBefore(AlertLevels, *Indices, Time);
		if (Index != INDEX_NONE)
		{
			return &AlertLevels[Index];
		}
	}
	return nullptr;
}

TOptional<uint8> FAIAwarenessTimeline::GetPeakAlertLevel(uint64 AgentId) const
{
	const TArray<int32>* Indices = AlertLevelsByAgent.Find(AgentId);
	if (!Indices || Indices->IsEmpty())
	{
		return {};
	}

	// Start from the first change's old level: an NPC already alerted when the trace started may only calm down.
	uint8 Peak = AlertLevels[(*Indices)[0]].OldLevel;
	for (const int32 Index : *Indices)
	{
		const uint8 Level = AlertLevels[Index].NewLevel;
		if (GetOrder(UE::AIAwarenessInsights::NameDomains::AlertLevel, Level) > GetOrder(UE::AIAwarenessInsights::NameDomains::AlertLevel, Peak))
		{
			Peak = Level;
		}
	}
	return Peak;
}

TOptional<float> FAIAwarenessTimeline::GetMeterAt(uint64 AgentId, double Time) const
{
	if (const TArray<int32>* Indices = MetersByAgent.Find(AgentId))
	{
		const int32 Index = UE::AIAwarenessInsights::Private::FindLastIndexAtOrBefore(Meters, *Indices, Time);
		if (Index != INDEX_NONE)
		{
			return Meters[Index].NewValue;
		}
	}
	return {};
}

void FAIAwarenessTimeline::EnumerateNoisesInRange(double StartTime, double EndTime, TFunctionRef<void(const FAIAwarenessNoiseRecord&)> Callback) const
{
	UE::AIAwarenessInsights::Private::EnumerateInRange(Noises, StartTime, EndTime, Callback);
}

void FAIAwarenessTimeline::EnumeratePerceivedInRange(double StartTime, double EndTime, TFunctionRef<void(const FAIAwarenessPerceivedRecord&)> Callback) const
{
	UE::AIAwarenessInsights::Private::EnumerateInRange(Perceived, StartTime, EndTime, Callback);
}

void FAIAwarenessTimeline::EnumerateAgentAlertLevels(uint64 AgentId, TFunctionRef<void(const FAIAwarenessAlertLevelRecord&)> Callback) const
{
	UE::AIAwarenessInsights::Private::EnumerateIndexed(AlertLevels, AlertLevelsByAgent, AgentId, Callback);
}

void FAIAwarenessTimeline::EnumerateAgentMeter(uint64 AgentId, TFunctionRef<void(const FAIAwarenessMeterRecord&)> Callback) const
{
	UE::AIAwarenessInsights::Private::EnumerateIndexed(Meters, MetersByAgent, AgentId, Callback);
}

void FAIAwarenessTimeline::EnumerateAgentPerceived(uint64 AgentId, TFunctionRef<void(const FAIAwarenessPerceivedRecord&)> Callback) const
{
	UE::AIAwarenessInsights::Private::EnumerateIndexed(Perceived, PerceivedByAgent, AgentId, Callback);
}

void FAIAwarenessTimeline::EnumerateAgentPerceptionStates(uint64 AgentId, TFunctionRef<void(const FAIAwarenessPerceptionStateRecord&)> Callback) const
{
	UE::AIAwarenessInsights::Private::EnumerateIndexed(PerceptionStates, PerceptionStatesByAgent, AgentId, Callback);
}

void FAIAwarenessTimeline::EnumerateAgentGoals(uint64 AgentId, TFunctionRef<void(const FAIAwarenessGoalRecord&)> Callback) const
{
	UE::AIAwarenessInsights::Private::EnumerateIndexed(Goals, GoalsByAgent, AgentId, Callback);
}

void FAIAwarenessTimeline::EnumerateSharesInRange(double StartTime, double EndTime, TFunctionRef<void(const FAIAwarenessShareRecord&)> Callback) const
{
	UE::AIAwarenessInsights::Private::EnumerateInRange(Shares, StartTime, EndTime, Callback);
}

void FAIAwarenessTimeline::EnumerateGroupThreatsInRange(double StartTime, double EndTime, TFunctionRef<void(const FAIAwarenessGroupThreatRecord&)> Callback) const
{
	UE::AIAwarenessInsights::Private::EnumerateInRange(GroupThreats, StartTime, EndTime, Callback);
}

void FAIAwarenessTimeline::EnumerateAgentSharesReceived(uint64 AgentId, TFunctionRef<void(const FAIAwarenessShareRecord&)> Callback) const
{
	UE::AIAwarenessInsights::Private::EnumerateIndexed(Shares, SharesByReceiver, AgentId, Callback);
}

void FAIAwarenessTimeline::EnumerateAgentSharesSent(uint64 AgentId, TFunctionRef<void(const FAIAwarenessShareRecord&)> Callback) const
{
	UE::AIAwarenessInsights::Private::EnumerateIndexed(Shares, SharesBySender, AgentId, Callback);
}

void FAIAwarenessTimeline::EnumerateGroupShares(uint64 GroupId, TFunctionRef<void(const FAIAwarenessShareRecord&)> Callback) const
{
	UE::AIAwarenessInsights::Private::EnumerateIndexed(Shares, SharesByGroup, GroupId, Callback);
}

void FAIAwarenessTimeline::EnumerateGroupThreats(uint64 GroupId, TFunctionRef<void(const FAIAwarenessGroupThreatRecord&)> Callback) const
{
	UE::AIAwarenessInsights::Private::EnumerateIndexed(GroupThreats, GroupThreatsByGroup, GroupId, Callback);
}

void FAIAwarenessTimeline::EnumerateAgentGroupReports(uint64 AgentId, TFunctionRef<void(const FAIAwarenessGroupThreatRecord&)> Callback) const
{
	UE::AIAwarenessInsights::Private::EnumerateIndexed(GroupThreats, GroupReportsByReporter, AgentId, Callback);
}

void FAIAwarenessTimeline::EnumerateGroups(TFunctionRef<void(uint64)> Callback) const
{
	TSet<uint64> GroupIds;
	for (const TPair<uint64, FAIAwarenessAgentInfo>& Pair : Agents)
	{
		if (Pair.Value.Kind == UE::AIAwarenessInsights::SourceKinds::Group)
		{
			GroupIds.Add(Pair.Key);
		}
	}
	// Groups whose Agent record was lost (trace started mid-session) still appear through their events.
	for (const TPair<uint64, TArray<int32>>& Pair : SharesByGroup)
	{
		GroupIds.Add(Pair.Key);
	}
	for (const TPair<uint64, TArray<int32>>& Pair : GroupThreatsByGroup)
	{
		GroupIds.Add(Pair.Key);
	}

	TArray<uint64> Sorted = GroupIds.Array();
	Sorted.Sort();
	for (const uint64 GroupId : Sorted)
	{
		Callback(GroupId);
	}
}

TArray<FAIAwarenessGroupMemory> FAIAwarenessTimeline::GetGroupMemoryAt(uint64 GroupId, double Time) const
{
	TArray<FAIAwarenessGroupMemory> Memory;
	const TArray<int32>* Indices = GroupThreatsByGroup.Find(GroupId);
	if (!Indices)
	{
		return Memory;
	}

	for (const int32 Index : *Indices)
	{
		const FAIAwarenessGroupThreatRecord& Record = GroupThreats[Index];
		if (Record.Time > Time)
		{
			break;
		}

		const int32 MemoryIndex = Memory.IndexOfByPredicate([&Record](const FAIAwarenessGroupMemory& Entry) { return Entry.TargetId == Record.TargetId; });
		if (Record.Change == EAIAwarenessGroupThreatChangeKind::Forgotten)
		{
			if (MemoryIndex != INDEX_NONE)
			{
				Memory.RemoveAt(MemoryIndex);
			}
			continue;
		}

		FAIAwarenessGroupMemory& Entry = MemoryIndex != INDEX_NONE ? Memory[MemoryIndex] : Memory.AddDefaulted_GetRef();
		Entry.TargetId = Record.TargetId;
		if (Record.Change != EAIAwarenessGroupThreatChangeKind::ReporterLeft)
		{
			Entry.Reporters.AddUnique(Record.ReporterId);
		}
		if (Record.Change == EAIAwarenessGroupThreatChangeKind::ReportedSeeing)
		{
			Entry.SeeingReporters.AddUnique(Record.ReporterId);
		}
		else
		{
			Entry.SeeingReporters.Remove(Record.ReporterId);
		}
	}
	return Memory;
}

TArray<uint64> FAIAwarenessTimeline::GetGroupReporters(uint64 GroupId, uint64 TargetId, double Time) const
{
	TArray<uint64> Reporters;
	if (const TArray<int32>* Indices = GroupThreatsByGroup.Find(GroupId))
	{
		for (const int32 Index : *Indices)
		{
			const FAIAwarenessGroupThreatRecord& Record = GroupThreats[Index];
			if (Record.Time > Time)
			{
				break;
			}
			if (Record.TargetId != TargetId)
			{
				continue;
			}

			if (Record.Change == EAIAwarenessGroupThreatChangeKind::Forgotten)
			{
				Reporters.Reset();
			}
			else if (Record.Change != EAIAwarenessGroupThreatChangeKind::ReporterLeft)
			{
				Reporters.AddUnique(Record.ReporterId);
			}
		}
	}
	return Reporters;
}

bool FAIAwarenessTimeline::DidNoiseEscalate(const FAIAwarenessNoiseRecord& Noise) const
{
	using namespace UE::AIAwarenessInsights;

	const double WindowEnd = Noise.Time + UE::AIAwarenessInsights::Private::EscalationWindowSeconds;
	for (const FAIAwarenessNoiseListenerRecord& Listener : Noise.Listeners)
	{
		if (Listener.Result != NoiseListenerResultHeard)
		{
			continue;
		}

		// Per-agent indices are in time order, so start at the first record inside the window and stop after it.
		if (const TArray<int32>* Indices = AlertLevelsByAgent.Find(Listener.ListenerId))
		{
			const int32 First = Algo::LowerBoundBy(*Indices, Noise.Time, [this](int32 Index) { return AlertLevels[Index].Time; });
			for (int32 Position = First; Position < Indices->Num() && AlertLevels[(*Indices)[Position]].Time <= WindowEnd; ++Position)
			{
				// An NPC that escalated while targeting someone else did not escalate because of this noise.
				const FAIAwarenessAlertLevelRecord& Record = AlertLevels[(*Indices)[Position]];
				const bool bTargetMatches = Record.CurrentTargetId == 0 || Record.CurrentTargetId == Noise.InstigatorId;
				if (bTargetMatches && GetOrder(NameDomains::AlertLevel, Record.NewLevel) > GetOrder(NameDomains::AlertLevel, Record.OldLevel))
				{
					return true;
				}
			}
		}

		if (const TArray<int32>* Indices = PerceptionStatesByAgent.Find(Listener.ListenerId))
		{
			const int32 First = Algo::LowerBoundBy(*Indices, Noise.Time, [this](int32 Index) { return PerceptionStates[Index].Time; });
			for (int32 Position = First; Position < Indices->Num() && PerceptionStates[(*Indices)[Position]].Time <= WindowEnd; ++Position)
			{
				const FAIAwarenessPerceptionStateRecord& Record = PerceptionStates[(*Indices)[Position]];
				// Only a hearing-caused increase can come from this noise.
				if (Record.TargetId == Noise.InstigatorId
					&& GetStimulusCategory(Record.Cause) == NameDomains::HearingCategory
					&& GetOrder(NameDomains::PerceptionState, Record.NewState) > GetOrder(NameDomains::PerceptionState, Record.OldState))
				{
					return true;
				}
			}
		}
	}
	return false;
}

FAIAwarenessSummary FAIAwarenessTimeline::ComputeSummary() const
{
	using namespace UE::AIAwarenessInsights;

	FAIAwarenessSummary Summary;
	Summary.NoiseCount = Noises.Num();

	TMap<FString, int32> EscalationsByTag;
	for (const FAIAwarenessNoiseRecord& Noise : Noises)
	{
		if (Noise.HeardCount > 0)
		{
			++Summary.HeardNoiseCount;
		}
		if (DidNoiseEscalate(Noise))
		{
			++EscalationsByTag.FindOrAdd(Noise.Tag);
		}
	}

	const FAIAwarenessPerceivedRecord* FirstSensed = nullptr;
	for (const FAIAwarenessPerceivedRecord& Record : Perceived)
	{
		if (!Record.bSensed)
		{
			continue;
		}
		FirstSensed = FirstSensed ? FirstSensed : &Record;
		++Summary.StimulusCountByCategory.FindOrAdd(GetStimulusCategory(Record.Sense));
		if (!Record.bIsGoal)
		{
			++Summary.IgnoredNonGoalCount;
		}
	}

	// The max level is the one with the highest Order among those named or observed.
	TOptional<uint8> MaxLevel;
	auto ConsiderLevel = [this, &MaxLevel](uint8 Level)
	{
		if (!MaxLevel.IsSet() || GetOrder(NameDomains::AlertLevel, Level) > GetOrder(NameDomains::AlertLevel, MaxLevel.GetValue()))
		{
			MaxLevel = Level;
		}
	};
	if (const TMap<uint8, FNameEntry>* Table = NameTables.Find(NameDomains::AlertLevel))
	{
		for (const TPair<uint8, FNameEntry>& Pair : *Table)
		{
			ConsiderLevel(Pair.Key);
		}
	}
	for (const FAIAwarenessAlertLevelRecord& Record : AlertLevels)
	{
		// An old level can be the highest recorded, e.g. an NPC already alerted when the trace started.
		ConsiderLevel(Record.OldLevel);
		ConsiderLevel(Record.NewLevel);
	}

	for (const TPair<uint64, TArray<int32>>& Pair : AlertLevelsByAgent)
	{
		++Summary.AgentsPeakingAtLevel.FindOrAdd(GetPeakAlertLevel(Pair.Key).GetValue());
	}

	if (MaxLevel.IsSet() && FirstSensed)
	{
		const FAIAwarenessAlertLevelRecord* FirstMax = AlertLevels.FindByPredicate([&MaxLevel](const FAIAwarenessAlertLevelRecord& Record) { return Record.NewLevel == MaxLevel.GetValue(); });
		if (FirstMax && FirstMax->Time >= FirstSensed->Time)
		{
			Summary.FirstStimulusToFirstMaxLevelSeconds = FirstMax->Time - FirstSensed->Time;
		}
	}

	for (const TPair<FString, int32>& Pair : EscalationsByTag)
	{
		Summary.TopEscalatingTags.Emplace(Pair.Key, Pair.Value);
	}
	Summary.TopEscalatingTags.Sort([](const TPair<FString, int32>& A, const TPair<FString, int32>& B)
	{
		return A.Value != B.Value ? A.Value > B.Value : A.Key < B.Key;
	});
	if (Summary.TopEscalatingTags.Num() > UE::AIAwarenessInsights::Private::MaxTopEscalatingTags)
	{
		Summary.TopEscalatingTags.SetNum(UE::AIAwarenessInsights::Private::MaxTopEscalatingTags);
	}

	// Earliest sensed stimulus per (observer, source), to tell whether a share came before the NPC knew for itself.
	TMap<TPair<uint64, uint64>, double> FirstSensedTimes;
	for (const FAIAwarenessPerceivedRecord& Record : Perceived)
	{
		if (Record.bSensed)
		{
			FirstSensedTimes.FindOrAdd({ Record.ObserverId, Record.SourceId }, Record.Time);
		}
	}

	TSet<uint64> AwareThroughSharingFirst;
	for (const FAIAwarenessShareRecord& Share : Shares)
	{
		if (!Share.bAccepted)
		{
			++Summary.RejectedShareCount;
			continue;
		}
		++Summary.AcceptedShareCount;
		const double* FirstSensedTime = FirstSensedTimes.Find({ Share.ReceiverId, Share.TargetId });
		if (!FirstSensedTime || *FirstSensedTime > Share.Time)
		{
			AwareThroughSharingFirst.Add(Share.ReceiverId);
		}
	}
	Summary.AgentsAwareThroughSharingFirst = AwareThroughSharingFirst.Num();

	return Summary;
}

TOptional<double> FAIAwarenessTimeline::GetFirstAwarenessEventTime() const
{
	TOptional<double> First;
	auto Consider = [&First](double Time)
	{
		if (!First.IsSet() || Time < First.GetValue())
		{
			First = Time;
		}
	};

	// Each array is in time order, so only its first qualifying record matters.
	if (const FAIAwarenessPerceivedRecord* FirstSensed = Perceived.FindByPredicate([](const FAIAwarenessPerceivedRecord& Record) { return Record.bSensed; }))
	{
		Consider(FirstSensed->Time);
	}
	if (!PerceptionStates.IsEmpty())
	{
		Consider(PerceptionStates[0].Time);
	}
	if (!Goals.IsEmpty())
	{
		Consider(Goals[0].Time);
	}
	if (!Meters.IsEmpty())
	{
		Consider(Meters[0].Time);
	}
	if (!AlertLevels.IsEmpty())
	{
		Consider(AlertLevels[0].Time);
	}
	if (const FAIAwarenessShareRecord* FirstAccepted = Shares.FindByPredicate([](const FAIAwarenessShareRecord& Record) { return Record.bAccepted; }))
	{
		Consider(FirstAccepted->Time);
	}
	return First;
}

const FString& FAIAwarenessTimeline::GetStimulusCategory(uint8 Sense) const
{
	if (const FNameEntry* Category = FindNameEntry(UE::AIAwarenessInsights::NameDomains::StimulusCategory, Sense))
	{
		return Category->Name;
	}
	if (const FNameEntry* SenseName = FindNameEntry(UE::AIAwarenessInsights::NameDomains::StimType, Sense))
	{
		return SenseName->Name;
	}
	return UE::AIAwarenessInsights::Private::GetNumberString(Sense);
}

void FAIAwarenessTimeline::EnumerateStimulusCategories(TFunctionRef<void(const FString&)> Callback) const
{
	TSet<uint8> Senses;
	for (const FAIAwarenessPerceivedRecord& Record : Perceived)
	{
		Senses.Add(Record.Sense);
	}
	for (const FAIAwarenessPerceptionStateRecord& Record : PerceptionStates)
	{
		Senses.Add(Record.Cause);
	}

	TSet<FString> Categories;
	if (!Noises.IsEmpty())
	{
		Categories.Add(UE::AIAwarenessInsights::NameDomains::HearingCategory);
	}
	for (const uint8 Sense : Senses)
	{
		Categories.Add(GetStimulusCategory(Sense));
	}

	TArray<FString> Sorted = Categories.Array();
	Sorted.Sort();
	for (const FString& Category : Sorted)
	{
		Callback(Category);
	}
}

const FString& FAIAwarenessTimeline::GetSourceKind(uint64 AgentId) const
{
	static const FString Other(UE::AIAwarenessInsights::SourceKinds::Other);
	// Sources without an agent record are actors that are not pawns, e.g. projectiles.
	const FAIAwarenessAgentInfo* Agent = Agents.Find(AgentId);
	return Agent && !Agent->Kind.IsEmpty() ? Agent->Kind : Other;
}

void FAIAwarenessTimeline::EnumerateSourceKinds(TFunctionRef<void(const FString&)> Callback) const
{
	using namespace UE::AIAwarenessInsights;

	TSet<uint64> SourceIds;
	for (const FAIAwarenessNoiseRecord& Noise : Noises)
	{
		SourceIds.Add(Noise.InstigatorId);
	}
	for (const FAIAwarenessPerceivedRecord& Record : Perceived)
	{
		SourceIds.Add(Record.SourceId);
	}
	for (const FAIAwarenessPerceptionStateRecord& Record : PerceptionStates)
	{
		SourceIds.Add(Record.TargetId);
	}
	for (const FAIAwarenessShareRecord& Record : Shares)
	{
		SourceIds.Add(Record.TargetId);
	}
	for (const FAIAwarenessGroupThreatRecord& Record : GroupThreats)
	{
		SourceIds.Add(Record.TargetId);
	}

	TSet<FString> Kinds;
	for (const uint64 SourceId : SourceIds)
	{
		const FString& Kind = GetSourceKind(SourceId);
		if (Kind != SourceKinds::Group)
		{
			Kinds.Add(Kind);
		}
	}

	const TCHAR* const Order[] = { SourceKinds::Player, SourceKinds::NPC, SourceKinds::Other };
	UE::AIAwarenessInsights::Private::EnumerateInPreferredOrder(Kinds, Order, Callback);
}

bool FAIAwarenessTimeline::IsAwarenessAgent(uint64 AgentId) const
{
	return GetSourceKind(AgentId) == UE::AIAwarenessInsights::SourceKinds::NPC;
}

bool FAIAwarenessTimeline::IsGroup(uint64 AgentId) const
{
	const FAIAwarenessAgentInfo* Agent = Agents.Find(AgentId);
	return (Agent && Agent->Kind == UE::AIAwarenessInsights::SourceKinds::Group) || SharesByGroup.Contains(AgentId) || GroupThreatsByGroup.Contains(AgentId);
}

FString FAIAwarenessTimeline::GetGroupTypeName(uint64 GroupId) const
{
	const FAIAwarenessAgentInfo* Agent = Agents.Find(GroupId);
	return Agent && !Agent->Model.IsEmpty() ? Agent->Model : FString(UE::AIAwarenessInsights::SourceKinds::Group);
}
