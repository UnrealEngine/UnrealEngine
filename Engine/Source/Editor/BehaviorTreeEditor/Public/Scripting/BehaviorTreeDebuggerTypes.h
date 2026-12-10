// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Scripting/BehaviorTreeInspectionTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "BehaviorTreeDebuggerTypes.generated.h"

class UBehaviorTreeGraphNode;

/** A breakpoint on a task or composite node of a Behavior Tree graph, as the editor draws it. */
USTRUCT()
struct FBehaviorTreeBreakpoint
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UBehaviorTreeGraphNode> Node = nullptr;

	/** A disabled breakpoint stays on the node and never stops the session. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bEnabled = false;
};

/** What the Behavior Tree editor's debugger shows on one graph node for the shown step. */
USTRUCT()
struct FBehaviorTreeDebuggerNodeState
{
	GENERATED_BODY()

	/** A main graph node: the root, a task, a composite, or a decorator or service of one. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UBehaviorTreeGraphNode> Node = nullptr;

	/** The node instance's execution index; a composite decorator reports its first index, the root node -1. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 ExecutionIndex = INDEX_NONE;

	/** The node is on the active path or among the active auxiliary and parallel nodes of the shown step. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bActive = false;

	/** The search that led to the shown step passed through the node and the node passed. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bSearchPassed = false;

	/** The search that led to the shown step passed through the node and the node failed. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bSearchFailed = false;

	/** The node's position on that search path, triggers not counted; -1 when the search did not pass through it, 0 for a trigger only. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 SearchPathIndex = INDEX_NONE;

	/** The node triggered the search; a decorator's trigger is also reported on the node it hangs from, as drawn. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bSearchTrigger = false;

	/** The node requested a search that was discarded; reported on the owning node as for bSearchTrigger. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bDiscardedSearchTrigger = false;

	/**
	 * The breakpoint arrow is drawn on the node: the last breakpoint the session stopped on, which the editor keeps drawing after a
	 * resume and after the session ends. A decorator on the root composite (index 65535) can show it when no breakpoint was hit;
	 * GetBreakpointHit ignores both.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bBreakpointTrigger = false;

	/**
	 * The runtime description the node shows in place of its static one; empty when it shows the static one.
	 * For the newest step it is refreshed on every editor tick; for an older step it is the text recorded with that step.
	 * A composite decorator shows its inner decorators as "[index] text" lines.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	FString RuntimeDescription;
};

/** The breakpoint the debugger stopped the session on, while the editor still shows it. */
USTRUCT()
struct FBehaviorTreeBreakpointHit
{
	GENERATED_BODY()

	/** The session is paused on a breakpoint and the shown step has the breakpoint's node active; the other fields are set only then. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bHit = false;

	/** The node carrying the breakpoint. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UBehaviorTreeGraphNode> Node = nullptr;

	/** The active nodes of the shown step, in graph walk order; Node is among them. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UBehaviorTreeGraphNode>> ActiveNodes;

	/**
	 * The execution step id of the shown step; the step of the hit until the script steps through history.
	 * INDEX_NONE equals FBehaviorTreeExecutionStep::InvalidExecutionId.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	int32 StepId = INDEX_NONE;
};

/** The execution step the Behavior Tree editor's debugger shows, with the Blackboard panel's saved and current values. */
USTRUCT()
struct FBehaviorTreeDebuggerStep
{
	GENERATED_BODY()

	/** The shown step's execution step id; INDEX_NONE, which equals FBehaviorTreeExecutionStep::InvalidExecutionId, when the editor shows no step. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 StepId = INDEX_NONE;

	/** The shown step is the newest one recorded. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bShowingCurrentState = false;

	/** Game time in seconds at which the shown step was recorded; 0 when no step is shown. */
	UPROPERTY(meta = (PythonReadOnly))
	double TimeStamp = 0.0;

	/** Game time in seconds of the current values; 0 when no step is shown. */
	UPROPERTY(meta = (PythonReadOnly))
	double CurrentTimeStamp = 0.0;

	/**
	 * The main graph nodes carrying a debugger mark or showing a runtime description, in graph walk order from the root.
	 * A node on a branch that is not running is listed with bActive false when it shows one: a Cooldown decorator's time left,
	 * a Blackboard decorator's value and pass or fail. With no step shown only a stale breakpoint arrow is left.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FBehaviorTreeDebuggerNodeState> Nodes;

	/**
	 * Every key of the editor's blackboard, parents first, with its value at the shown step; a key the step did not record has
	 * an empty value. Empty when no step is shown.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FBlackboardValueDescription> SavedBlackboardValues;

	/** The same keys with their current values; empty when no step is shown. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FBlackboardValueDescription> CurrentBlackboardValues;
};
