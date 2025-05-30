// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_STATETREE_TRACE

#include "Trace/Trace.h"
#include "Containers/ContainersFwd.h"
#include "Containers/UnrealString.h"
#include "Containers/StringView.h"


struct FStateTreeExecutionFrame;
class UStateTree;
struct FStateTreeDataView;
struct FStateTreeActiveStates;
struct FStateTreeInstanceDebugId;
struct FStateTreeIndex16;
struct FStateTreeStateHandle;
struct FStateTreeTransitionSource;
enum class EStateTreeStateSelectionBehavior : uint8;
enum class EStateTreeRunStatus : uint8;
enum class EStateTreeTraceEventType : uint8;
enum class EStateTreeUpdatePhase : uint8;
namespace ELogVerbosity { enum Type : uint8; }

UE_TRACE_CHANNEL_EXTERN(StateTreeDebugChannel, STATETREEMODULE_API)

namespace UE::StateTreeTrace
{

/** Struct allowing StateTree nodes to add (or replace) a custom string to the trace event */
struct FNodeCustomDebugData
{
	enum class EMergePolicy: uint8
	{
		Unset,
		Append,
		Override
	};

	FNodeCustomDebugData() = default;

	FNodeCustomDebugData(FStringView TraceDebuggerString, const EMergePolicy MergePolicy): TraceDebuggerString(TraceDebuggerString)
	, MergePolicy(MergePolicy)
	{
	}

	FNodeCustomDebugData(FNodeCustomDebugData&& Other)
		: TraceDebuggerString(MoveTemp(Other.TraceDebuggerString))
		, MergePolicy(Other.MergePolicy)
	{
		Other.Reset();
	}

	FNodeCustomDebugData& operator=(FNodeCustomDebugData&& Other)
	{
		if (this == &Other)
		{
			return *this;
		}
		TraceDebuggerString = MoveTemp(Other.TraceDebuggerString);
		MergePolicy = Other.MergePolicy;
		Other.Reset();
		return *this;
	}

	bool IsSet() const
	{
		return MergePolicy != EMergePolicy::Unset && !TraceDebuggerString.IsEmpty();
	}

	void Reset()
	{
		TraceDebuggerString.Reset();
		MergePolicy = EMergePolicy::Unset;
	}

	bool ShouldOverrideDataView() const
	{
		return MergePolicy == EMergePolicy::Override;
	}
	bool ShouldAppendToDataView() const
	{
		return MergePolicy == EMergePolicy::Append;
	}

	FStringView GetTraceDebuggerString() const
	{
		return TraceDebuggerString;
	}

private:
	FString TraceDebuggerString;
	EMergePolicy MergePolicy = EMergePolicy::Unset;
};

void RegisterGlobalDelegates();
void UnregisterGlobalDelegates();
void OutputAssetDebugIdEvent(const UStateTree* StateTree, FStateTreeIndex16 AssetDebugId);
void OutputPhaseScopeEvent(const UObject* Owner, FStateTreeInstanceDebugId InstanceId, EStateTreeUpdatePhase Phase, EStateTreeTraceEventType EventType, FStateTreeStateHandle StateHandle);
void OutputInstanceLifetimeEvent(const UObject* Owner, FStateTreeInstanceDebugId InstanceId, const UStateTree* StateTree, const TCHAR* InstanceName, EStateTreeTraceEventType EventType);
void OutputInstanceAssetEvent(const UObject* Owner, FStateTreeInstanceDebugId InstanceId, const UStateTree* StateTree);
void OutputInstanceFrameEvent(const UObject* Owner, FStateTreeInstanceDebugId InstanceId, const FStateTreeExecutionFrame* Frame);
void OutputLogEventTrace(const UObject* Owner, FStateTreeInstanceDebugId InstanceId, ELogVerbosity::Type Verbosity, const TCHAR* Fmt, ...);
void OutputStateEventTrace(const UObject* Owner, FStateTreeInstanceDebugId InstanceId, FStateTreeStateHandle StateHandle, EStateTreeTraceEventType EventType);
void OutputTaskEventTrace(const UObject* Owner, FStateTreeInstanceDebugId InstanceId, FNodeCustomDebugData&& DebugData, FStateTreeIndex16 TaskIdx, FStateTreeDataView DataView, EStateTreeTraceEventType EventType, EStateTreeRunStatus Status);
void OutputEvaluatorEventTrace(const UObject* Owner, FStateTreeInstanceDebugId InstanceId, FNodeCustomDebugData&& DebugData, FStateTreeIndex16 EvaluatorIdx, FStateTreeDataView DataView, EStateTreeTraceEventType EventType);
void OutputConditionEventTrace(const UObject* Owner, FStateTreeInstanceDebugId InstanceId, FNodeCustomDebugData&& DebugData, FStateTreeIndex16 ConditionIdx, FStateTreeDataView DataView, EStateTreeTraceEventType EventType);
void OutputTransitionEventTrace(const UObject* Owner, FStateTreeInstanceDebugId InstanceId, FStateTreeTransitionSource TransitionSource, EStateTreeTraceEventType EventType);
void OutputActiveStatesEventTrace(const UObject* Owner, FStateTreeInstanceDebugId InstanceId, TConstArrayView<FStateTreeExecutionFrame> ActiveFrames);

UE_DEPRECATED(5.6, "This method will no longer be exposed publicly.")
FStateTreeIndex16 FindOrAddDebugIdForAsset(const UStateTree* StateTree);
UE_DEPRECATED(5.7, "Use the overload taking a pointer to the UObject owner instead.")
void OutputPhaseScopeEvent(FStateTreeInstanceDebugId InstanceId, EStateTreeUpdatePhase Phase, EStateTreeTraceEventType EventType, FStateTreeStateHandle StateHandle);
UE_DEPRECATED(5.7, "Use the overload taking a pointer to the UObject owner instead.")
void OutputInstanceLifetimeEvent(FStateTreeInstanceDebugId InstanceId, const UStateTree* StateTree, const TCHAR* InstanceName, EStateTreeTraceEventType EventType);
UE_DEPRECATED(5.7, "Use the overload taking a pointer to the UObject owner instead.")
void OutputInstanceAssetEvent(FStateTreeInstanceDebugId InstanceId, const UStateTree* StateTree);
UE_DEPRECATED(5.7, "Use the overload taking a pointer to the UObject owner instead.")
void OutputInstanceFrameEvent(FStateTreeInstanceDebugId InstanceId, const FStateTreeExecutionFrame* Frame);
UE_DEPRECATED(5.7, "Use the overload taking a pointer to the UObject owner instead.")
void OutputLogEventTrace(FStateTreeInstanceDebugId InstanceId, ELogVerbosity::Type Verbosity, const TCHAR* Fmt, ...);
UE_DEPRECATED(5.7, "Use the overload taking a pointer to the UObject owner instead.")
void OutputStateEventTrace(FStateTreeInstanceDebugId InstanceId, FStateTreeStateHandle StateHandle, EStateTreeTraceEventType EventType);
UE_DEPRECATED(5.7, "Use the overload taking a pointer to the UObject owner instead.")
void OutputTaskEventTrace(FStateTreeInstanceDebugId InstanceId, FNodeCustomDebugData&& DebugData, FStateTreeIndex16 TaskIdx, FStateTreeDataView DataView, EStateTreeTraceEventType EventType, EStateTreeRunStatus Status);
UE_DEPRECATED(5.7, "Use the overload taking a pointer to the UObject owner instead.")
void OutputEvaluatorEventTrace(FStateTreeInstanceDebugId InstanceId, FNodeCustomDebugData&& DebugData, FStateTreeIndex16 EvaluatorIdx, FStateTreeDataView DataView, EStateTreeTraceEventType EventType);
UE_DEPRECATED(5.7, "Use the overload taking a pointer to the UObject owner instead.")
void OutputConditionEventTrace(FStateTreeInstanceDebugId InstanceId, FNodeCustomDebugData&& DebugData, FStateTreeIndex16 ConditionIdx, FStateTreeDataView DataView, EStateTreeTraceEventType EventType);
UE_DEPRECATED(5.7, "Use the overload taking a pointer to the UObject owner instead.")
void OutputTransitionEventTrace(FStateTreeInstanceDebugId InstanceId, FStateTreeTransitionSource TransitionSource, EStateTreeTraceEventType EventType);
UE_DEPRECATED(5.7, "Use the overload taking a pointer to the UObject owner instead.")
void OutputActiveStatesEventTrace(FStateTreeInstanceDebugId InstanceId, TConstArrayView<FStateTreeExecutionFrame> ActiveFrames);

} // UE::StateTreeTrace

#define TRACE_STATETREE_INSTANCE_EVENT(Owner, InstanceID, StateTree, InstanceName, EventType) \
	UE::StateTreeTrace::OutputInstanceLifetimeEvent(Owner, InstanceID, StateTree, InstanceName, EventType);

#define TRACE_STATETREE_INSTANCE_FRAME_EVENT(Owner, InstanceID, Frame) \
	UE::StateTreeTrace::OutputInstanceFrameEvent(Owner, InstanceID, Frame);

#define TRACE_STATETREE_PHASE_EVENT(Owner, InstanceID, Phase, EventType, StateHandle) \
	UE::StateTreeTrace::OutputPhaseScopeEvent(Owner, InstanceID, Phase, EventType, StateHandle); \

#define TRACE_STATETREE_LOG_EVENT(Owner, InstanceId, TraceVerbosity, Format, ...) \
	if (UE_TRACE_CHANNELEXPR_IS_ENABLED(StateTreeDebugChannel)) \
	{ \
		UE::StateTreeTrace::OutputLogEventTrace(Owner, InstanceId, ELogVerbosity::TraceVerbosity, Format, ##__VA_ARGS__); \
	}

#define TRACE_STATETREE_STATE_EVENT(Owner, InstanceId, StateHandle, EventType) \
	if (UE_TRACE_CHANNELEXPR_IS_ENABLED(StateTreeDebugChannel)) \
	{ \
		UE::StateTreeTrace::OutputStateEventTrace(Owner, InstanceId, StateHandle, EventType); \
	}

#define TRACE_STATETREE_TASK_EVENT(Owner, InstanceId, DebugData, TaskIdx, DataView, EventType, Status) \
	if (UE_TRACE_CHANNELEXPR_IS_ENABLED(StateTreeDebugChannel)) \
	{ \
		UE::StateTreeTrace::OutputTaskEventTrace(Owner, InstanceId, DebugData, TaskIdx, DataView, EventType, Status); \
	}

#define TRACE_STATETREE_EVALUATOR_EVENT(Owner, InstanceId, DebugData, EvaluatorIdx, DataView, EventType) \
	if (UE_TRACE_CHANNELEXPR_IS_ENABLED(StateTreeDebugChannel)) \
	{ \
		UE::StateTreeTrace::OutputEvaluatorEventTrace(Owner, InstanceId, DebugData, EvaluatorIdx, DataView, EventType); \
	}

#define TRACE_STATETREE_CONDITION_EVENT(Owner, InstanceId, DebugData, ConditionIdx, DataView, EventType) \
	if (UE_TRACE_CHANNELEXPR_IS_ENABLED(StateTreeDebugChannel)) \
	{ \
		UE::StateTreeTrace::OutputConditionEventTrace(Owner, InstanceId, DebugData, ConditionIdx, DataView, EventType); \
	}

#define TRACE_STATETREE_TRANSITION_EVENT(Owner, InstanceId, TransitionIdx, EventType) \
	if (UE_TRACE_CHANNELEXPR_IS_ENABLED(StateTreeDebugChannel)) \
	{ \
		UE::StateTreeTrace::OutputTransitionEventTrace(Owner, InstanceId, TransitionIdx, EventType); \
	}

#define TRACE_STATETREE_ACTIVE_STATES_EVENT(Owner, InstanceId, ActivateFrames) \
		UE::StateTreeTrace::OutputActiveStatesEventTrace(Owner, InstanceId, ActivateFrames);

#else //WITH_STATETREE_TRACE

#define TRACE_STATETREE_INSTANCE_EVENT(...)
#define TRACE_STATETREE_INSTANCE_FRAME_EVENT(...)
#define TRACE_STATETREE_PHASE_EVENT(...)
#define TRACE_STATETREE_LOG_EVENT(...)
#define TRACE_STATETREE_STATE_EVENT(...)
#define TRACE_STATETREE_TASK_EVENT(...)
#define TRACE_STATETREE_EVALUATOR_EVENT(...)
#define TRACE_STATETREE_CONDITION_EVENT(...)
#define TRACE_STATETREE_TRANSITION_EVENT(...)
#define TRACE_STATETREE_ACTIVE_STATES_EVENT(...)

#endif // WITH_STATETREE_TRACE
