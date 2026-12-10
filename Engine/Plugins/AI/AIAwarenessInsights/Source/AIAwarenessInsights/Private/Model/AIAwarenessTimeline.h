// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/Tuple.h"

/** Name table domains the game describes its enum codes in (see FAIAwarenessTrace::TraceNameTableEntry). */
namespace UE::AIAwarenessInsights::NameDomains
{
	inline const TCHAR* const AlertLevel = TEXT("AlertLevel");
	inline const TCHAR* const PerceptionState = TEXT("PerceptionState");
	inline const TCHAR* const NoiseListenerResult = TEXT("NoiseListenerResult");
	inline const TCHAR* const StimType = TEXT("StimType");
	/** Maps a StimType code to its category name (Hearing, Sight, ...). Noises always belong to HearingCategory. */
	inline const TCHAR* const StimulusCategory = TEXT("StimCategory");
	inline const TCHAR* const HearingCategory = TEXT("Hearing");
	inline const TCHAR* const ShareMechanism = TEXT("ShareMechanism");
	inline const TCHAR* const ShareResult = TEXT("ShareResult");
	/** Filter category of shares and group threat reports; not a stimulus category, but hidden with the same switch. */
	inline const TCHAR* const SharingCategory = TEXT("Sharing");
}

/** Agent kinds (FAIAwarenessTraceAgent::Kind) the viewer understands; see FAIAwarenessTimeline::GetSourceKind. */
namespace UE::AIAwarenessInsights::SourceKinds
{
	inline const TCHAR* const Player = TEXT("Player");
	inline const TCHAR* const NPC = TEXT("NPC");
	inline const TCHAR* const Other = TEXT("Other");
	/** Agents NPCs report threats to and share through; never a stimulus source, so it has no filter checkbox. */
	inline const TCHAR* const Group = TEXT("Group");
}

/**
 * Mirrors EAIAwarenessGroupThreatChange of the AIAwarenessTrace module (AIAwarenessTrace.h), whose values travel in
 * GroupThreatChanged events. Keep the values in sync.
 */
enum class EAIAwarenessGroupThreatChangeKind : uint8
{
	ReportedSeeing,
	ReportedLKP,
	ReporterLeft,
	Forgotten
};

struct FAIAwarenessAgentInfo
{
	uint64 AgentId = 0;
	FString Name;
	FString ClassName;
	FString Model;
	/** Player, NPC, Group or Other (see SourceKinds); empty is treated as Other. */
	FString Kind;
};

struct FAIAwarenessNoiseListenerRecord
{
	uint64 ListenerId = 0;
	float Distance = 0.f;
	float EffectiveRange = 0.f;
	uint8 Result = 0;
};

struct FAIAwarenessNoiseRecord
{
	uint32 NoiseId = 0;
	double Time = 0.0;
	uint64 InstigatorId = 0;
	FVector Location = FVector::ZeroVector;
	float Loudness = 0.f;
	float EventMaxRange = 0.f;
	float AudibleRadius = 0.f;
	bool bAudibleRadiusIsUpperBound = false;
	uint16 HeardCount = 0;
	FString Tag;
	TArray<FAIAwarenessNoiseListenerRecord> Listeners;
};

struct FAIAwarenessPerceivedRecord
{
	double Time = 0.0;
	uint64 ObserverId = 0;
	uint64 SourceId = 0;
	uint8 Sense = 0;
	FVector StimLocation = FVector::ZeroVector;
	float Strength = 0.f;
	FString Tag;
	bool bSensed = true;
	bool bIsGoal = true;
	/** Index into GetNoises() of the noise this stimulus came from, or INDEX_NONE. Set by AddPerceived. */
	int32 NoiseIndex = INDEX_NONE;
};

struct FAIAwarenessPerceptionStateRecord
{
	double Time = 0.0;
	uint64 ObserverId = 0;
	uint64 TargetId = 0;
	uint8 Cause = 0;
	uint8 OldState = 0;
	uint8 NewState = 0;
};

struct FAIAwarenessGoalRecord
{
	double Time = 0.0;
	uint64 ObserverId = 0;
	uint64 NewGoalId = 0;
	bool bPropagated = false;
};

struct FAIAwarenessMeterRecord
{
	double Time = 0.0;
	uint64 ObserverId = 0;
	float OldValue = 0.f;
	float NewValue = 0.f;
	float ThresholdSuspicious = 0.f;
	float ThresholdThreatened = 0.f;
};

struct FAIAwarenessAlertLevelRecord
{
	double Time = 0.0;
	uint64 ObserverId = 0;
	uint8 OldLevel = 0;
	uint8 NewLevel = 0;
	uint64 CurrentTargetId = 0;
	FVector Location = FVector::ZeroVector;
};

struct FAIAwarenessShareRecord
{
	double Time = 0.0;
	uint64 SenderId = 0;
	/** Group the share went through, or 0. Equal to SenderId when the group relayed what it remembers. */
	uint64 GroupId = 0;
	uint64 ReceiverId = 0;
	uint64 TargetId = 0;
	FVector Location = FVector::ZeroVector;
	uint8 Mechanism = 0;
	uint8 Result = 0;
	bool bAccepted = false;
	/** Shares with the same nonzero id and target were offered together; 0 when not part of a fan-out. */
	uint32 FanOutId = 0;
};

struct FAIAwarenessGroupThreatRecord
{
	double Time = 0.0;
	uint64 GroupId = 0;
	/** 0 for Forgotten. */
	uint64 ReporterId = 0;
	uint64 TargetId = 0;
	EAIAwarenessGroupThreatChangeKind Change = EAIAwarenessGroupThreatChangeKind::ReportedSeeing;
	FVector Location = FVector::ZeroVector;
};

/** What a group remembers about one target at a point in time, rebuilt from its GroupThreatChanged records. */
struct FAIAwarenessGroupMemory
{
	uint64 TargetId = 0;
	/** Every member that reported the target since the group last forgot it, in first-report order. */
	TArray<uint64> Reporters;
	/** Members whose latest report is Seeing and who have not left. */
	TArray<uint64> SeeingReporters;
};

struct FAIAwarenessSummary
{
	int32 NoiseCount = 0;
	/** Noises with HeardCount > 0. */
	int32 HeardNoiseCount = 0;
	/** Sensed Perceived records per stimulus category (expired stimuli, bSensed == false, are not counted). */
	TMap<FString, int32> StimulusCountByCategory;
	/** Sensed Perceived records with bIsGoal == false. */
	int32 IgnoredNonGoalCount = 0;
	/** Alert level value -> number of agents whose highest level was that one. */
	TMap<uint8, int32> AgentsPeakingAtLevel;
	/** First Perceived -> first alert level change into the level with the highest Order. */
	TOptional<double> FirstStimulusToFirstMaxLevelSeconds;
	/** The noise tags that most often led to an escalation, by count descending then tag ascending. */
	TArray<TPair<FString, int32>> TopEscalatingTags;
	int32 AcceptedShareCount = 0;
	int32 RejectedShareCount = 0;
	/** NPCs that were given awareness of a target by a share before they sensed that target themselves. */
	int32 AgentsAwareThroughSharingFirst = 0;
};

/**
 * In-memory model of an AIAwareness trace. Independent of TraceServices so it can be unit tested.
 * Records must be added in non-decreasing time order, which holds because all events come from the game thread.
 */
class FAIAwarenessTimeline
{
public:
	/** NoiseListener Result that means the listener heard the noise (part of the trace contract). */
	static constexpr uint8 NoiseListenerResultHeard = 0;

	void AddNameTableEntry(const FString& Domain, uint8 Value, const FString& Name, uint8 Order);
	/** Falls back to the numeric value when the name table has no entry. */
	FString GetName(const FString& Domain, uint8 Value) const;
	/** Falls back to the value itself when the name table has no entry. */
	uint8 GetOrder(const FString& Domain, uint8 Value) const;
	/** Every entry of the domain's name table, by Order then Value. */
	void EnumerateNames(const FString& Domain, TFunctionRef<void(uint8 Value, const FString& Name, uint8 Order)> Callback) const;

	/** Category of a sense (StimType code) from the StimCategory name table; falls back to the sense's name, then its number. */
	const FString& GetStimulusCategory(uint8 Sense) const;
	/** Categories that have data in this trace (noises count as Hearing), sorted. */
	void EnumerateStimulusCategories(TFunctionRef<void(const FString&)> Callback) const;
	/** True when the trace has shares or group threat reports. */
	bool HasSharingData() const { return !Shares.IsEmpty() || !GroupThreats.IsEmpty(); }

	void AddAgent(const FAIAwarenessAgentInfo& Agent);
	/** Agent name, or its id in hex when no Agent record was received (e.g. trace started mid-session). */
	FString GetAgentDisplayName(uint64 AgentId) const;
	const FAIAwarenessAgentInfo* FindAgent(uint64 AgentId) const;
	void EnumerateAgents(TFunctionRef<void(const FAIAwarenessAgentInfo&)> Callback) const;

	/** The agent's Kind (see UE::AIAwarenessInsights::SourceKinds); Other for unknown agents and an empty Kind. */
	const FString& GetSourceKind(uint64 AgentId) const;
	/** True for agents whose awareness the views draw (NPCs): the map halo, the NPC list and the timing tracks all use this. */
	bool IsAwarenessAgent(uint64 AgentId) const;
	/** True for groups: Kind "Group", or the GroupId of a share or a group threat record. */
	bool IsGroup(uint64 AgentId) const;
	/** What the game calls the group, from its awareness model; "Group" when unknown. */
	FString GetGroupTypeName(uint64 GroupId) const;
	/** Source kinds of stimuli, perception changes and noises in this trace: Player, NPC, Other, then any other kind sorted. */
	void EnumerateSourceKinds(TFunctionRef<void(const FString&)> Callback) const;

	void AddNoise(const FAIAwarenessNoiseRecord& Noise);
	/** Returns false, and drops the record, when NoiseId is unknown. */
	bool AddNoiseListener(uint32 NoiseId, const FAIAwarenessNoiseListenerRecord& Listener);
	/** Correlates the stimulus with the most recent prior noise from the same instigator at the same location that this observer was a listener of. */
	void AddPerceived(const FAIAwarenessPerceivedRecord& Perceived);
	void AddPerceptionState(const FAIAwarenessPerceptionStateRecord& Record);
	void AddGoal(const FAIAwarenessGoalRecord& Record);
	void AddMeter(const FAIAwarenessMeterRecord& Record);
	void AddAlertLevel(const FAIAwarenessAlertLevelRecord& Record);
	void AddShare(const FAIAwarenessShareRecord& Record);
	void AddGroupThreat(const FAIAwarenessGroupThreatRecord& Record);

	/** The agent's latest alert level change at or before Time, or nullptr. */
	const FAIAwarenessAlertLevelRecord* FindAlertLevelAt(uint64 AgentId, double Time) const;
	/** The highest alert level the agent was at, including the level it had before its first recorded change; unset without changes. */
	TOptional<uint8> GetPeakAlertLevel(uint64 AgentId) const;
	TOptional<float> GetMeterAt(uint64 AgentId, double Time) const;

	void EnumerateNoisesInRange(double StartTime, double EndTime, TFunctionRef<void(const FAIAwarenessNoiseRecord&)> Callback) const;
	void EnumeratePerceivedInRange(double StartTime, double EndTime, TFunctionRef<void(const FAIAwarenessPerceivedRecord&)> Callback) const;
	const TArray<FAIAwarenessNoiseRecord>& GetNoises() const { return Noises; }

	void EnumerateAgentAlertLevels(uint64 AgentId, TFunctionRef<void(const FAIAwarenessAlertLevelRecord&)> Callback) const;
	void EnumerateAgentMeter(uint64 AgentId, TFunctionRef<void(const FAIAwarenessMeterRecord&)> Callback) const;
	void EnumerateAgentPerceived(uint64 AgentId, TFunctionRef<void(const FAIAwarenessPerceivedRecord&)> Callback) const;
	void EnumerateAgentPerceptionStates(uint64 AgentId, TFunctionRef<void(const FAIAwarenessPerceptionStateRecord&)> Callback) const;
	void EnumerateAgentGoals(uint64 AgentId, TFunctionRef<void(const FAIAwarenessGoalRecord&)> Callback) const;

	void EnumerateSharesInRange(double StartTime, double EndTime, TFunctionRef<void(const FAIAwarenessShareRecord&)> Callback) const;
	void EnumerateGroupThreatsInRange(double StartTime, double EndTime, TFunctionRef<void(const FAIAwarenessGroupThreatRecord&)> Callback) const;
	/** Shares the agent received, in time order. */
	void EnumerateAgentSharesReceived(uint64 AgentId, TFunctionRef<void(const FAIAwarenessShareRecord&)> Callback) const;
	/** Shares the agent (an NPC or a group) sent, in time order. */
	void EnumerateAgentSharesSent(uint64 AgentId, TFunctionRef<void(const FAIAwarenessShareRecord&)> Callback) const;
	/** Shares that went through the group or that it relayed, in time order. */
	void EnumerateGroupShares(uint64 GroupId, TFunctionRef<void(const FAIAwarenessShareRecord&)> Callback) const;
	/** Every change of the group's threat memory (reports, reporters leaving, forgotten targets), in time order. */
	void EnumerateGroupThreats(uint64 GroupId, TFunctionRef<void(const FAIAwarenessGroupThreatRecord&)> Callback) const;
	/** Threat reports the agent made to groups (ReportedSeeing, ReportedLKP, ReporterLeft), in time order. */
	void EnumerateAgentGroupReports(uint64 AgentId, TFunctionRef<void(const FAIAwarenessGroupThreatRecord&)> Callback) const;
	/** Every agent IsGroup accepts, sorted by id. */
	void EnumerateGroups(TFunctionRef<void(uint64)> Callback) const;

	/**
	 * Members that had reported TargetId to the group at or before Time, since the group last forgot it, in first-report
	 * order. This is who the group's knowledge came from, even after they died or left, which the game does not remember.
	 */
	TArray<uint64> GetGroupReporters(uint64 GroupId, uint64 TargetId, double Time) const;
	/** Every target the group remembers at Time, by first report. */
	TArray<FAIAwarenessGroupMemory> GetGroupMemoryAt(uint64 GroupId, double Time) const;

	FAIAwarenessSummary ComputeSummary() const;

	/** Time of the earliest agent reaction (sensed stimulus, perception, goal, meter or alert change, or accepted share); noises alone don't count. */
	TOptional<double> GetFirstAwarenessEventTime() const;

	/** Increments on every Add*, so views can rebuild their caches. */
	uint32 GetChangeSerial() const { return ChangeSerial; }

private:
	struct FNameEntry
	{
		FString Name;
		uint8 Order = 0;
	};

	const FNameEntry* FindNameEntry(const FString& Domain, uint8 Value) const;
	bool DidNoiseEscalate(const FAIAwarenessNoiseRecord& Noise) const;

	TMap<FString, TMap<uint8, FNameEntry>> NameTables;
	TMap<uint64, FAIAwarenessAgentInfo> Agents;
	TArray<FAIAwarenessNoiseRecord> Noises;
	TMap<uint32, int32> NoiseIndexById;
	TArray<FAIAwarenessPerceivedRecord> Perceived;
	TArray<FAIAwarenessPerceptionStateRecord> PerceptionStates;
	TArray<FAIAwarenessGoalRecord> Goals;
	TArray<FAIAwarenessMeterRecord> Meters;
	TArray<FAIAwarenessAlertLevelRecord> AlertLevels;
	TArray<FAIAwarenessShareRecord> Shares;
	TArray<FAIAwarenessGroupThreatRecord> GroupThreats;

	// Per-agent indices into the arrays above, in time order.
	TMap<uint64, TArray<int32>> AlertLevelsByAgent;
	TMap<uint64, TArray<int32>> MetersByAgent;
	TMap<uint64, TArray<int32>> PerceivedByAgent;
	TMap<uint64, TArray<int32>> PerceptionStatesByAgent;
	TMap<uint64, TArray<int32>> GoalsByAgent;
	TMap<uint64, TArray<int32>> SharesByReceiver;
	TMap<uint64, TArray<int32>> SharesBySender;
	TMap<uint64, TArray<int32>> SharesByGroup;
	TMap<uint64, TArray<int32>> GroupThreatsByGroup;
	TMap<uint64, TArray<int32>> GroupReportsByReporter;

	uint32 ChangeSerial = 0;
};
