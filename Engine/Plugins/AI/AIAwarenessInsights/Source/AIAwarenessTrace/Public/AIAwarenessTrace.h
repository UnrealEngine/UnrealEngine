// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Trace/Trace.h"

/**
 * This API is experimental and subject to change.
 *
 * AIAwareness trace channel: records how AI agents perceive noises, change perception state, goals, alertness and
 * alert levels, and how they share awareness with each other and with groups, for display in Unreal Insights (Spatial and
 * Timing views).
 *
 * Enable with -trace=AIAwareness, or Trace.File at runtime. Enabling it also enables ObjectTracking, which gives the viewer
 * agent positions, unless Trace.AIAwareness.EnableObjectTracking is 0.
 *
 * The channel is game agnostic: enum values are sent as uint8 codes, and their display names are described once per
 * trace session with TraceNameTableEntry. Agent ids are FObjectTrace::GetObjectId of the agent's pawn, which lets the
 * analyzer join events with ObjectTracking positions.
 *
 * All functions must be called from the game thread.
 */

#ifndef UE_TRACE_AI_AWARENESS_ENABLED
	#define UE_TRACE_AI_AWARENESS_ENABLED (UE_TRACE_ENABLED && !UE_BUILD_SHIPPING)
#endif // UE_TRACE_AI_AWARENESS_ENABLED

#if UE_TRACE_AI_AWARENESS_ENABLED

#include "Containers/StringView.h"
#include "Math/Vector.h"

struct FAIAwarenessTraceAgent
{
	uint64 AgentId = 0;
	FStringView Name;
	FStringView ClassName;
	/** Which awareness model drives this agent. Tells the viewer which events to expect. */
	FStringView Model;
	/** Who this agent is as a stimulus source, for the viewer's source filter: Player, NPC, Group or Other. */
	FStringView Kind;
};

struct FAIAwarenessTraceNoise
{
	/** From FAIAwarenessTrace::AllocateNoiseId. NoiseListener events reference it. */
	uint32 NoiseId = 0;
	uint64 InstigatorId = 0;
	FVector Location = FVector::ZeroVector;
	float Loudness = 0.f;
	/** 0 means unlimited. */
	float EventMaxRange = 0.f;
	/** Radius drawn on the map: the largest effective range among candidate listeners, or an upper bound when there were none. */
	float AudibleRadius = 0.f;
	bool bAudibleRadiusIsUpperBound = false;
	uint16 HeardCount = 0;
	FStringView Tag;
};

struct FAIAwarenessTraceNoiseListener
{
	uint32 NoiseId = 0;
	uint64 ListenerId = 0;
	float Distance = 0.f;
	float EffectiveRange = 0.f;
	/**
	 * Game defined code, named in the NoiseListenerResult name table domain.
	 * 0 must mean the listener heard the noise: the viewer counts listeners with Result 0 as having heard it.
	 */
	uint8 Result = 0;
};

struct FAIAwarenessTracePerceived
{
	uint64 ObserverId = 0;
	uint64 SourceId = 0;
	uint8 Sense = 0;
	FVector StimLocation = FVector::ZeroVector;
	/** 0 or less when the observer lost the source (e.g. lost sight); the viewer shows such stimuli as lost. */
	float Strength = 0.f;
	FStringView Tag;
	bool bSensed = true;
	/** False when the stimulus could not affect the observer because the source is not its goal. */
	bool bIsGoal = true;
};

struct FAIAwarenessTracePerceptionState
{
	uint64 ObserverId = 0;
	uint64 TargetId = 0;
	uint8 Cause = 0;
	uint8 OldState = 0;
	uint8 NewState = 0;
};

struct FAIAwarenessTraceGoal
{
	uint64 ObserverId = 0;
	uint64 NewGoalId = 0;
	bool bPropagated = false;
};

struct FAIAwarenessTraceMeter
{
	uint64 ObserverId = 0;
	float OldValue = 0.f;
	float NewValue = 0.f;
	float ThresholdSuspicious = 0.f;
	float ThresholdThreatened = 0.f;
};

struct FAIAwarenessTraceAlertLevel
{
	uint64 ObserverId = 0;
	uint8 OldLevel = 0;
	uint8 NewLevel = 0;
	uint64 CurrentTargetId = 0;
	FVector Location = FVector::ZeroVector;
};

/**
 * One agent passing its awareness of a target to another agent. Emitted by the receiver, which knows the outcome.
 * Senders and groups are agents too; a group (e.g. a squad or encounter) is registered with Kind "Group".
 */
struct FAIAwarenessTraceShare
{
	uint64 SenderId = 0;
	/** The group the share went through, or 0. Equal to SenderId when the group itself relays what it remembers. */
	uint64 GroupId = 0;
	uint64 ReceiverId = 0;
	uint64 TargetId = 0;
	/** Position of the target the receiver was given. */
	FVector Location = FVector::ZeroVector;
	/** Game defined code, named in the ShareMechanism name table domain. */
	uint8 Mechanism = 0;
	/** Game defined code, named in the ShareResult name table domain. */
	uint8 Result = 0;
	/** True when the receiver took the awareness, whether it was new or refreshed what it knew. */
	bool bAccepted = false;
	/** Shares with the same nonzero id and target were offered together (e.g. one broadcast to several receivers). */
	uint32 FanOutId = 0;
};

/**
 * How a group's memory of a target changed. Fixed by the channel so the viewer can reason about it.
 * Mirrored by EAIAwarenessGroupThreatChangeKind in the AIAwarenessInsights module; keep the values in sync.
 */
enum class EAIAwarenessGroupThreatChange : uint8
{
	/** A member reported it can see the target. */
	ReportedSeeing,
	/** A member reported the target's last known position. */
	ReportedLKP,
	/** A member stopped reporting (it left the group, died or stopped running the reporting logic). */
	ReporterLeft,
	/** The group forgot the target. ReporterId is 0. */
	Forgotten
};

struct FAIAwarenessTraceGroupThreat
{
	uint64 GroupId = 0;
	/** The member that reported. Equal to GroupId when the report came from outside the members (e.g. a script). */
	uint64 ReporterId = 0;
	uint64 TargetId = 0;
	EAIAwarenessGroupThreatChange Change = EAIAwarenessGroupThreatChange::ReportedSeeing;
	FVector Location = FVector::ZeroVector;
};

class FAIAwarenessTrace
{
public:
	/** True while the AIAwareness channel is enabled. */
	AIAWARENESSTRACE_API static bool IsTracing();

	/** Changes for each new trace session (channel enabled or new capture). Emitters re-send NameTable and Agent records when it changes. */
	AIAWARENESSTRACE_API static uint32 GetSessionSerial();

	AIAWARENESSTRACE_API static uint32 AllocateNoiseId();

	/** Names a game-defined code. Order ranks the values of a domain; for AlertLevel and PerceptionState a higher Order means more alert. */
	AIAWARENESSTRACE_API static void TraceNameTableEntry(FStringView Domain, uint8 Value, FStringView Name, uint8 Order);
	AIAWARENESSTRACE_API static void TraceAgent(const FAIAwarenessTraceAgent& Agent);
	/** Emit before the noise's TraceNoiseListener calls. */
	AIAWARENESSTRACE_API static void TraceNoise(const FAIAwarenessTraceNoise& Noise);
	AIAWARENESSTRACE_API static void TraceNoiseListener(const FAIAwarenessTraceNoiseListener& Listener);
	AIAWARENESSTRACE_API static void TracePerceived(const FAIAwarenessTracePerceived& Perceived);
	AIAWARENESSTRACE_API static void TracePerceptionStateChanged(const FAIAwarenessTracePerceptionState& Change);
	AIAWARENESSTRACE_API static void TraceGoalChanged(const FAIAwarenessTraceGoal& Change);
	AIAWARENESSTRACE_API static void TraceAlertnessMeterChanged(const FAIAwarenessTraceMeter& Change);
	AIAWARENESSTRACE_API static void TraceAlertLevelChanged(const FAIAwarenessTraceAlertLevel& Change);
	AIAWARENESSTRACE_API static void TraceAwarenessShared(const FAIAwarenessTraceShare& Share);
	AIAWARENESSTRACE_API static void TraceGroupThreatChanged(const FAIAwarenessTraceGroupThreat& Change);
};

#endif // UE_TRACE_AI_AWARENESS_ENABLED
