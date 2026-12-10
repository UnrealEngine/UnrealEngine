// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "GameplayTagContainer.h"
#include "HAL/Platform.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "BehaviorTreeInspectionTypes.generated.h"

class UBehaviorTree;
class UBTAuxiliaryNode;
class UBTNode;
class UBTTask_RunBehaviorDynamic;
class UBTTaskNode;

/** Script mirror of EBTActiveNode, the state of a tree instance's active node. */
UENUM()
enum class EBehaviorTreeActiveNodeType : uint8
{
	Composite,
	ActiveTask,
	AbortingTask,
	InactiveTask,
};

/** Script mirror of EBTDescriptionVerbosity: Basic is what the Gameplay Debugger shows, Detailed what the Visual Logger records. */
UENUM()
enum class EBehaviorTreeDescriptionVerbosity : uint8
{
	Basic,
	Detailed,
};

/** One entry of a running component's instance stack: the subtree pushed at that depth and what it is executing. */
USTRUCT()
struct FBehaviorTreeInstanceInfo
{
	GENERATED_BODY()

	/** The asset this instance runs. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UBehaviorTree> Tree = nullptr;

	/**
	 * The active node's template: the node of the tree template the component runs (UBehaviorTreeManager's copy of the
	 * asset), not the asset's own node and not the per-run instance.
	 * Shared by every component running the tree; do not write to it.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UBTNode> ActiveNode = nullptr;

	/** What ActiveNode is doing: running a composite, or a task that is active, aborting or inactive. */
	UPROPERTY(meta = (PythonReadOnly))
	EBehaviorTreeActiveNodeType ActiveNodeType = EBehaviorTreeActiveNodeType::Composite;

	/**
	 * Templates of the decorators and services this instance keeps ticking.
	 * Shared by every component running the tree; do not write to them.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UBTAuxiliaryNode>> ActiveAuxNodes;

	/**
	 * Templates of the tasks still active beside the active node; a parallel task that is aborting is not listed.
	 * Shared by every component running the tree; do not write to them.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<TObjectPtr<UBTTaskNode>> ParallelTasks;
};

/** Why a node appears in a runtime description. */
UENUM()
enum class EBehaviorTreeRuntimeNodeKind : uint8
{
	/** On the chain from the instance's root to its active node; what the Gameplay Debugger and Visual Logger show. */
	ActivePath,
	/** A decorator or service the instance keeps ticking. */
	AuxNode,
	/** A task still active beside the active node under a parallel composite; aborting ones are not listed. */
	ParallelTask,
};

/** A node of a running tree with the description its class gives at this moment. */
USTRUCT()
struct FBehaviorTreeNodeRuntimeInfo
{
	GENERATED_BODY()

	/** Position of the node's instance on the component's stack, root tree first. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 InstanceIndex = INDEX_NONE;

	/** Why the node is listed: on the active path, an aux node being ticked, or a parallel task. */
	UPROPERTY(meta = (PythonReadOnly))
	EBehaviorTreeRuntimeNodeKind Kind = EBehaviorTreeRuntimeNodeKind::ActivePath;

	/**
	 * The node of the tree template the component runs (UBehaviorTreeManager's copy of the asset), not the asset's own node.
	 * Shared by every component running the tree; do not write to it.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UBTNode> Node = nullptr;

	/**
	 * The per-run object: the node instance when the class creates one (null if it is missing), else Node.
	 * When it is Node, it is the shared template; do not write to it.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UBTNode> NodeInstance = nullptr;

	/**
	 * The node's depth-first index in its tree, the number UBehaviorTreeTypes::DescribeNodeHelper prints in brackets after the node name;
	 * INDEX_NONE when unset.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	int32 ExecutionIndex = INDEX_NONE;

	/** The name authored in the editor, else the class name without the part up to its first underscore (a Blueprint class: without _C). */
	UPROPERTY(meta = (PythonReadOnly))
	FString NodeName;

	/** The node's static description followed by its runtime values, the line the debug views print. */
	UPROPERTY(meta = (PythonReadOnly))
	FString RuntimeDescription;

	/** The runtime values alone, one entry each (remaining wait time, cooldown left, current subtree, ...). */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FString> RuntimeValues;
};

/** One blackboard key with the value text the Visual Logger records and the Gameplay Debugger prints after the key name; keys in key-ID order. */
USTRUCT()
struct FBlackboardValueDescription
{
	GENERATED_BODY()

	/** The key as the blackboard asset names it, parent assets included; the type is only visible through Value's form. */
	UPROPERTY(meta = (PythonReadOnly))
	FName Key;

	/** The value as the key type prints it, without the key name. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Value;
};

/** Everything a running component shows at one moment: its stack, the described nodes and the blackboard. */
USTRUCT()
struct FBehaviorTreeRuntimeSnapshot
{
	GENERATED_BODY()

	/** The instance stack, root tree first. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FBehaviorTreeInstanceInfo> Instances;

	/** What DescribeActiveNodes returns for the component at the same verbosity, root instance first. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FBehaviorTreeNodeRuntimeInfo> ActiveNodes;

	/** Empty when the component has no blackboard. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FBlackboardValueDescription> BlackboardValues;

	/** The world's time in seconds when the snapshot was taken. */
	UPROPERTY(meta = (PythonReadOnly))
	double WorldTime = 0.0;
};

/** A Run Behavior Dynamic task of a tree on a component's stack and the subtree it currently runs. */
USTRUCT()
struct FBehaviorTreeDynamicSubtreeSlot
{
	GENERATED_BODY()

	/** The tag SetDynamicSubtree and InjectDynamicSubtree address the slot by. */
	UPROPERTY(meta = (PythonReadOnly))
	FGameplayTag InjectionTag;

	/** The task's per-run instance, which holds the injected subtree. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UBTTask_RunBehaviorDynamic> NodeInstance = nullptr;

	/** The subtree the task was authored with. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UBehaviorTree> DefaultTree = nullptr;

	/** The subtree the task runs now: the last injected one, else the default. */
	UPROPERTY(meta = (PythonReadOnly))
	TObjectPtr<UBehaviorTree> CurrentTree = nullptr;

	/** Position of the task's instance on the component's stack, root tree first. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 InstanceIndex = INDEX_NONE;
};
