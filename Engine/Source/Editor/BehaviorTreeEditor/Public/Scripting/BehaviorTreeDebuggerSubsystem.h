// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "EditorSubsystem.h"
#include "HAL/Platform.h"
#include "Scripting/BehaviorTreeDebuggerTypes.h"
#include "UObject/ObjectMacros.h"

#include "BehaviorTreeDebuggerSubsystem.generated.h"

#define UE_API BEHAVIORTREEEDITOR_API

class UBehaviorTree;
class UBehaviorTreeComponent;
class UBehaviorTreeGraphNode;

/**
 * Script access to the Behavior Tree editor's debugger: breakpoints, the debugged instance, pausing and resuming the play session,
 * the breakpoint the session stopped on, and the shown execution step with stepping through its history.
 *
 * Every function taking a tree or a node needs the tree open in a Behavior Tree editor and raises otherwise; a node must be a
 * live node of its tree's main graph. Everything here is editor-session state, as in the editor: nothing is saved, no
 * transaction is recorded and no asset is dirtied.
 * The debugger evaluates breakpoints in its own tick, so a hit is observed by polling GetBreakpointHit or IsPlaySessionPaused
 * from a tick callback (unreal.register_slate_post_tick_callback) or between editor ticks, not inside one blocking script call.
 * History is read by stepping (StepBackInto and the other step functions) and reading GetShownStep after each step.
 */
UCLASS(MinimalAPI)
class UBehaviorTreeDebuggerSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * Puts an enabled breakpoint on a task or composite node; a node that already has one is left as it is.
	 * Outside a Play In Editor session the node is marked and the debugger picks the breakpoint up when the session starts,
	 * with no effect on the editor. During a session the editor's own command runs on the node: the editor switches to Behavior Tree
	 * mode, fronts the main graph tab and jumps to the node, and only the previous node selection is put back.
	 * @param Node raises when it cannot hold a breakpoint (decorators, services, the root)
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree|Debugger")
	static UE_API void AddBreakpoint(UBehaviorTreeGraphNode* Node);

	/**
	 * Removes the breakpoint from a node, with the side effects AddBreakpoint has during a Play In Editor session.
	 * @param Node raises when it has no breakpoint
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree|Debugger")
	static UE_API void RemoveBreakpoint(UBehaviorTreeGraphNode* Node);

	/**
	 * Enables or disables the breakpoint on a node, with the side effects AddBreakpoint has during a Play In Editor session;
	 * a breakpoint already in that state is left as it is.
	 * @param Node raises when it has no breakpoint
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree|Debugger")
	static UE_API void SetBreakpointEnabled(UBehaviorTreeGraphNode* Node, bool bEnabled);

	/**
	 * The breakpoints of a tree's main graph.
	 * @return one entry per node with a breakpoint, enabled or not, in graph node order
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree|Debugger")
	static UE_API TArray<FBehaviorTreeBreakpoint> GetBreakpoints(UBehaviorTree* BehaviorTree);

	/**
	 * The components the tree editor's instance dropdown lists: those whose last recorded execution step runs the tree at some depth.
	 * A component that has not recorded a step yet is not listed.
	 * @return empty outside a Play In Editor session
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree|Debugger")
	static UE_API TArray<UBehaviorTreeComponent*> GetDebuggableInstances(UBehaviorTree* BehaviorTree);

	/**
	 * Debugs Instance in the tree's editor, as picking it in the editor's dropdown does. Like the dropdown, this replaces the
	 * level editor's actor selection with the instance's pawn (or clears it when the instance has none).
	 * @param Instance raises unless GetDebuggableInstances lists it
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree|Debugger")
	static UE_API void SetDebuggedInstance(UBehaviorTree* BehaviorTree, UBehaviorTreeComponent* Instance);

	/**
	 * The component the tree's editor debugs. The editor names it by its controller's name, or its owner's label, and the
	 * component is found by that name among GetDebuggableInstances and the components running the tree in the Play In Editor world
	 * the debugger reads, which include one that has not recorded a step yet; raises when none or several of them carry the name, which
	 * includes a debugged component that stopped running the tree while the editor still shows it.
	 * @return null outside a Play In Editor session and when the editor shows that no debug object is selected
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree|Debugger")
	static UE_API UBehaviorTreeComponent* GetDebuggedInstance(UBehaviorTree* BehaviorTree);

	/** Pauses the Play In Editor session, as the editor's Pause button does; a paused session is left as it is. Raises without a session. */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree|Debugger")
	static UE_API void PausePlaySession();

	/** Resumes the Play In Editor session, as the editor's Resume button does; a running session is left as it is. Raises without a session. */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree|Debugger")
	static UE_API void ResumePlaySession();

	/** @return true when a Play In Editor session exists and every one of its game worlds is paused */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree|Debugger")
	static UE_API bool IsPlaySessionPaused();

	/**
	 * The breakpoint the session stopped on, read from what the editor shows: bHit is true while the session is paused, a node
	 * carries the breakpoint arrow and that node is active in the shown step. Stepping to a step where the node is inactive reads
	 * no hit, and stepping back to one where it is active reads the hit again with that step's id.
	 * The arrow stays after a resume until the tree records its next step, as the editor draws it, so a pause in between reads a hit.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree|Debugger")
	static UE_API FBehaviorTreeBreakpointHit GetBreakpointHit(UBehaviorTree* BehaviorTree);

	/**
	 * The execution step the tree's editor shows: the marks and runtime descriptions drawn on its main graph nodes and the
	 * Blackboard panel's saved and current values. With several instances of the tree on the debugged component's stack, the editor
	 * of each tree shows its own.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree|Debugger")
	static UE_API FBehaviorTreeDebuggerStep GetShownStep(UBehaviorTree* BehaviorTree);

	/**
	 * Shows the previous execution step, as the editor's Back: Into button does. A step into another tree opens and focuses that
	 * tree's editor, as the button does; read GetShownStep on that tree then.
	 * Raises without a Play In Editor session, when the session is not paused, and when there is no step in that direction
	 * (which includes having no debugged instance).
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree|Debugger")
	static UE_API void StepBackInto(UBehaviorTree* BehaviorTree);

	/** As StepBackInto, for the editor's Back: Over button. */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree|Debugger")
	static UE_API void StepBackOver(UBehaviorTree* BehaviorTree);

	/** As StepBackInto, for the editor's Forward: Into button. */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree|Debugger")
	static UE_API void StepForwardInto(UBehaviorTree* BehaviorTree);

	/** As StepBackInto, for the editor's Forward: Over button. */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree|Debugger")
	static UE_API void StepForwardOver(UBehaviorTree* BehaviorTree);

	/** As StepBackInto, for the editor's Step Out button. */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree|Debugger")
	static UE_API void StepOut(UBehaviorTree* BehaviorTree);
};

#undef UE_API
