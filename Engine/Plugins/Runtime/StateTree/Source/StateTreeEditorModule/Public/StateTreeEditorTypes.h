// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "PropertyBindingPath.h"
#include "PropertyBindingTypes.h"
#include "StateTreeDelegate.h"
#include "StateTreeExecutionTypes.h"
#include "StateTreePropertyBindings.h"
#include "UObject/Class.h"
#include "UObject/ObjectPtr.h"
#include "StateTreeEditorTypes.generated.h"

class UStateTree;
class UStateTreeState;

/** A binding address and its owner. Plain identity fields expose the path's editor-only identity to script. */
USTRUCT(meta = (PythonType))
struct FStateTreeBindingEndpoint
{
	GENERATED_BODY()

	FStateTreeBindingEndpoint() = default;
	FStateTreeBindingEndpoint(const FGuid InOwnerID, const FString& InPath, const FStateTreeBindableStructDesc& InOwner)
		: OwnerID(InOwnerID), Path(InPath), Owner(InOwner)
	{
	}

	UPROPERTY(meta = (PythonReadOnly))
	FGuid OwnerID;

	/** Typed address to pass directly to binding queries and edits. */
	UPROPERTY(meta = (PythonReadOnly))
	FPropertyBindingPath BindingPath;

	/** Internal property names, with an empty path addressing the whole owner. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Path;

	UPROPERTY(meta = (PythonReadOnly))
	FStateTreeBindableStructDesc Owner;

	UPROPERTY(meta = (PythonReadOnly))
	EStateTreePropertyUsage Usage = EStateTreePropertyUsage::Invalid;

	/** Evaluated only for an option or stored pairing; a standalone endpoint has no compatible pairing. */
	UPROPERTY(meta = (PythonReadOnly))
	EPropertyCompatibility Compatibility = EPropertyCompatibility::Incompatible;
};

/** A stored binding with addresses that Python can read and reuse. */
USTRUCT(meta = (PythonType))
struct FStateTreeBindingInfo
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	FStateTreePropertyPathBinding Binding;

	/** For output bindings, the source address is the destination of the copy. */
	UPROPERTY(meta = (PythonReadOnly))
	FStateTreeBindingEndpoint Source;

	UPROPERTY(meta = (PythonReadOnly))
	FStateTreeBindingEndpoint Target;

	/** Set only for a whole-task source bound to a delegate listener. */
	UPROPERTY(meta = (PythonReadOnly))
	TOptional<UE::StateTree::ETaskCompletionCondition> CompletionCondition;

	UPROPERTY(meta = (PythonReadOnly))
	FString Description;
};

/** What UStateTreeEditingSubsystem::RepairEditorData changed in a State Tree's editor data. */
USTRUCT(meta = (PythonType))
struct FStateTreeRepairReport
{
	GENERATED_BODY()

	/** Whether the editor data changed at all, including by fixes not listed below, such as a state link renamed to match its state. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bModified = false;

	/** States whose parent or outer did not match the hierarchy and was corrected. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UStateTreeState>> ReparentedStates;

	/** Nodes that shared their ID with another node and were given a new one. Their bindings were copied to the new ID. */
	UPROPERTY(meta = (PythonReadOnly))
	TMap<FGuid, FGuid> NewNodeIDToPreviousID;

	/**
	 * IDs of the nodes the pass removed, such as tasks or conditions the schema does not allow. Bindings into them are removed by the
	 * next repair or compile, so they are not in RemovedBindingCount.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FGuid> RemovedNodes;

	/** Bindings removed because their target no longer resolves, or because another binding already covers their target. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 RemovedBindingCount = 0;
};

/** Estimated runtime memory of one part of a compiled State Tree, as the editor's Statistics panel lists it. Sizes are in bytes. */
USTRUCT(meta = (PythonType))
struct FStateTreeMemoryUsageInfo
{
	GENERATED_BODY()

	/** The part's name in the Statistics panel, such as "State Tree Max" for the largest estimate of one running instance, or "State <name>" for a subtree. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Name;

	/**
	 * The root state of the subtree this part covers. None for the parts that cover the whole tree, and for a subtree whose root
	 * state has been removed since the last compile.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UStateTreeState> State;

	/** Nodes counted in this part's estimate. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 NodeCount = 0;

	/** Estimated memory of this part. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 EstimatedMemoryUsage = 0;

	/** Nodes in the largest subtree this part links to. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 ChildNodeCount = 0;

	/** Estimated memory of the largest subtree this part links to. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 EstimatedChildMemoryUsage = 0;
};

/** A task of an active state in a running State Tree, as UStateTreeEditingSubsystem::GetActiveStates reports it. */
USTRUCT(meta = (PythonType))
struct FStateTreeActiveTaskInfo
{
	GENERATED_BODY()

	/** The task's node ID in the editor data of the State Tree that holds it. */
	UPROPERTY(meta = (PythonReadOnly))
	FGuid ID;

	UPROPERTY(meta = (PythonReadOnly))
	FName Name;

	/** Running until the task finishes, then how it finished. */
	UPROPERTY(meta = (PythonReadOnly))
	EStateTreeRunStatus Status = EStateTreeRunStatus::Running;

	UPROPERTY(meta = (PythonReadOnly))
	bool bEnabled = true;

	/** Whether the task's status counts toward its state's completion. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bConsideredForCompletion = true;
};

/** An active state of a running State Tree and its tasks, as UStateTreeEditingSubsystem::GetActiveStates reports it. */
USTRUCT(meta = (PythonType))
struct FStateTreeActiveStateInfo
{
	GENERATED_BODY()

	/** The State Tree that holds the state: the running tree, or the tree of a linked asset it entered. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<const UStateTree> StateTree;

	/** The state's ID in the editor data of StateTree. Invalid for the entry that holds a tree's global tasks. */
	UPROPERTY(meta = (PythonReadOnly))
	FGuid StateID;

	/** None for the entry that holds a tree's global tasks. */
	UPROPERTY(meta = (PythonReadOnly))
	FName StateName;

	/** Whether this entry holds a tree's global tasks rather than a state. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bGlobalTasks = false;

	/** Running until the state's tasks complete it, then how it completed. */
	UPROPERTY(meta = (PythonReadOnly))
	EStateTreeRunStatus CompletionStatus = EStateTreeRunStatus::Running;

	UPROPERTY(meta = (PythonReadOnly))
	TArray<FStateTreeActiveTaskInfo> Tasks;
};

/** A property that matched a search, as UStateTreeEditingSubsystem::FindInStateTree reports it. */
USTRUCT(meta = (PythonType))
struct FStateTreeFindResult
{
	GENERATED_BODY()

	/** The State Tree that holds the property: the searched tree, or a linked asset it uses. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<const UStateTree> StateTree;

	/** The ID of the state that holds the property. Invalid for properties outside any state, such as global tasks and bindings. */
	UPROPERTY(meta = (PythonReadOnly))
	FGuid StateID;

	/** The ID of the node (task, condition, evaluator, consideration or property function) that holds the property, if any. */
	UPROPERTY(meta = (PythonReadOnly))
	FGuid NodeID;

	/** The property's path from StateTree's editor data, such as "SubTrees[0].Tasks[1].Node.Duration". */
	UPROPERTY(meta = (PythonReadOnly))
	FString PropertyPath;

	/** The property's value as text; for a node type match, the path of the node's struct or Blueprint class. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Value;
};

/** A State Tree simulation's state, as the Simulation tab shows it and UStateTreeEditingSubsystem's simulation functions report it. */
USTRUCT(meta = (PythonType))
struct FStateTreeSimulationState
{
	GENERATED_BODY()

	/** Running while the tree runs, then how it finished. */
	UPROPERTY(meta = (PythonReadOnly))
	EStateTreeRunStatus RunStatus = EStateTreeRunStatus::Unset;

	/** The active states, outermost first, with each state's completion status and its tasks' status, as GetActiveStates reports them. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FStateTreeActiveStateInfo> ActiveStates;

	/** Whether the simulation is stopped at a condition, waiting for ResolveSimulationCondition to decide its result. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bWaitingForCondition = false;

	/** The State Tree that holds the waiting condition: the simulated tree, or a linked asset it entered. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<const UStateTree> PendingConditionStateTree;

	/** The waiting condition's ID in the editor data of PendingConditionStateTree. */
	UPROPERTY(meta = (PythonReadOnly))
	FGuid PendingConditionID;

	/** The waiting condition's name, as the Simulation tab shows it. */
	UPROPERTY(meta = (PythonReadOnly))
	FName PendingConditionName;
};

/** A trace the State Tree debugger can analyse, as UStateTreeEditingSubsystem::GetDebuggerTraces reports it. */
USTRUCT(meta = (PythonType))
struct FStateTreeDebuggerTrace
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	int64 TraceID = INDEX_NONE;

	UPROPERTY(meta = (PythonReadOnly))
	FString Name;

	/** As the debugger's trace list shows the trace: its ID, platform, application, build configuration and target type. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Description;

	UPROPERTY(meta = (PythonReadOnly))
	FString Platform;

	UPROPERTY(meta = (PythonReadOnly))
	FString AppName;

	/** The process type that recorded the trace, such as Editor, Game, Client or Server. */
	UPROPERTY(meta = (PythonReadOnly))
	FString TargetType;
};

/** A State Tree instance recorded in a trace, as UStateTreeEditingSubsystem::GetDebuggerInstances reports it. */
USTRUCT(meta = (PythonType))
struct FStateTreeDebuggerInstance
{
	GENERATED_BODY()

	UPROPERTY(meta = (PythonReadOnly))
	int64 InstanceID = 0;

	/** The name the instance was recorded with, usually its owner's. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Name;

	/** The State Tree the instance runs. It runs the analysed tree, or uses it as a linked asset. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<const UStateTree> StateTree;

	/** The recorded world time the instance started at. */
	UPROPERTY(meta = (PythonReadOnly))
	double StartTime = 0.;

	/** The recorded world time the instance stopped at; meaningless while bActive. */
	UPROPERTY(meta = (PythonReadOnly))
	double EndTime = 0.;

	/** Whether the instance had not stopped when its events were last read. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bActive = false;
};

/** Where UStateTreeEditingSubsystem::StepDebugger moves the debugger, as the debugger's step buttons do. */
UENUM(meta = (PythonType))
enum class EStateTreeDebuggerStep : uint8
{
	/** The next frame where the active states change. */
	NextStateChange,
	/** The previous frame where the active states change. */
	PreviousStateChange,
	/** The next frame with events. */
	NextFrameWithEvents,
	/** The previous frame with events. */
	PreviousFrameWithEvents,
};

/** An active state in a recorded frame. */
USTRUCT(meta = (PythonType))
struct FStateTreeDebuggerActiveState
{
	GENERATED_BODY()

	/** The State Tree that holds the state: the instance's tree, or a linked asset it entered. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<const UStateTree> StateTree;

	/** The state's ID in the editor data of StateTree. */
	UPROPERTY(meta = (PythonReadOnly))
	FGuid StateID;

	UPROPERTY(meta = (PythonReadOnly))
	FName StateName;
};

/** A recorded event in a frame, as a row of the debugger's frame details. */
USTRUCT(meta = (PythonType))
struct FStateTreeDebuggerEvent
{
	GENERATED_BODY()

	/** How deep the row nests under the states and update phases that the frame's earlier events entered. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 Depth = 0;

	UPROPERTY(meta = (PythonReadOnly))
	FString Text;

	/** The rows the frame details show under the event: the node's recorded data, one property per line, then its debug text. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FString> Details;
};

/** What the debugger shows for the selected instance at its current time, as UStateTreeEditingSubsystem's debugger functions report it. */
USTRUCT(meta = (PythonType))
struct FStateTreeDebuggerFrame
{
	GENERATED_BODY()

	/** The analysed live trace; INDEX_NONE for a trace file. */
	UPROPERTY(meta = (PythonReadOnly))
	int64 TraceID = INDEX_NONE;

	/** The selected instance; INDEX_NONE when none is selected. */
	UPROPERTY(meta = (PythonReadOnly))
	int64 InstanceID = INDEX_NONE;

	/** The recorded world time the debugger is at. */
	UPROPERTY(meta = (PythonReadOnly))
	double Time = 0.;

	/** The latest recorded world time read from the trace so far. */
	UPROPERTY(meta = (PythonReadOnly))
	double LastRecordedTime = 0.;

	/** The selected instance's active states at Time, outermost first. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FStateTreeDebuggerActiveState> ActiveStates;

	/** The selected instance's events in the frame at Time, in the order the debugger's frame details list them. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FStateTreeDebuggerEvent> Events;
};

/**
 * Id Struct to uniquely identify an FStateTreeEditorColor instance.
 * An existing FStateTreeEditorColor instance can be found via UStateTreeEditorData::FindColor
 */
USTRUCT()
struct FStateTreeEditorColorRef
{
	GENERATED_BODY()

	FStateTreeEditorColorRef() = default;

	explicit FStateTreeEditorColorRef(const FGuid& ID)
		: ID(ID)
	{
	}

	bool operator==(const FStateTreeEditorColorRef& Other) const
	{
		return ID == Other.ID;
	}

	friend uint32 GetTypeHash(const FStateTreeEditorColorRef& ColorRef)
	{
		return GetTypeHash(ColorRef.ID);
	}

	UPROPERTY(EditDefaultsOnly, Category = "Theme")
	FGuid ID;
};

/**
 * Struct describing a Color, its display name and a unique identifier to get an instance via UStateTreeEditorData::FindColor
 */
USTRUCT()
struct FStateTreeEditorColor
{
	GENERATED_BODY()

	FStateTreeEditorColor()
		: ColorRef(FGuid::NewGuid())
	{
	}

	explicit FStateTreeEditorColor(const FStateTreeEditorColorRef& ColorRef)
		: ColorRef(ColorRef)
	{
	}

	/**
	 * Export Text Item override where properties marked with meta-data "StructExportTransient" are excluded from the exported string
	 * This is so that copy/pasting State Tree Color entries don't have the effect of also copying over these properties into a new entry.
	 * Since it works with meta-data, it's editor-only.
	 * Side note: The existing "TextExportTransient" / "DuplicateTransient" specifiers apply for uclass properties only
	 */ 
	STATETREEEDITORMODULE_API bool ExportTextItem(FString& OutValueString, const FStateTreeEditorColor& DefaultValue, UObject* OwnerObject, int32 PortFlags, UObject* ExportRootScope) const;

	bool operator==(const FStateTreeEditorColor& Other) const
	{
		return ColorRef == Other.ColorRef;
	}

	friend uint32 GetTypeHash(const FStateTreeEditorColor& InColor)
	{
		return GetTypeHash(InColor.ColorRef);
	}

	/** ID unique per State Tree Color Entry. Marked as struct export transient so that copy-pasting this entry does not result in the same repeating ID */
	UPROPERTY(VisibleAnywhere, Category = "Theme", meta=(StructExportTransient))
	FStateTreeEditorColorRef ColorRef;

	UPROPERTY(EditDefaultsOnly, Category = "Theme")
	FString DisplayName;

	UPROPERTY(EditDefaultsOnly, Category = "Theme", meta=(HideAlphaChannel))
	FLinearColor Color = FLinearColor(0.4f, 0.4f, 0.4f);
};

template<>
struct TStructOpsTypeTraits<FStateTreeEditorColor> : TStructOpsTypeTraitsBase2<FStateTreeEditorColor>
{
	enum
	{
		WithExportTextItem = true,
	};
};

/**
 * Struct describing a compiled delegate dispatcher.
 * To help with delta cooking/compilation. We want the same generated ID every time the asset compiles.
 */
USTRUCT()
struct FStateTreeEditorDelegateDispatcherCompiledBinding
{
	GENERATED_BODY()

	UPROPERTY()
	FPropertyBindingPath DispatcherPath;

	UPROPERTY()
	FStateTreeDelegateDispatcher ID;
};
