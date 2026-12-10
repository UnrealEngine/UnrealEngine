// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "EditorSubsystem.h"
#include "GameplayTagContainer.h"
#include "HAL/Platform.h"
#include "Scripting/BehaviorTreeInspectionTypes.h"
#include "UObject/ObjectMacros.h"

#include "BehaviorTreeInspectionSubsystem.generated.h"

#define UE_API BEHAVIORTREEEDITOR_API

class UBehaviorTree;
class UBehaviorTreeComponent;
class UBTNode;

/**
 * Access to running Behavior Trees for scripts: which components run a tree, what is on each
 * component's instance stack and which node is active; the one mutation is injecting a dynamic subtree.
 *
 * Every scripting function is static; component-targeted functions take the component and raise a script error when it has
 * no tree instance on its stack (not started, stopped, start pending, or failed to start). IsRunning and IsPaused on
 * the component are the genuine-answer bools; a paused component still answers here.
 * Every node returned, by GetActiveNode or inside the structs of GetInstanceStack, DescribeActiveNodes and DescribeRunningTree,
 * is a template, except a per-run node instance (FBehaviorTreeNodeRuntimeInfo::NodeInstance and FBehaviorTreeDynamicSubtreeSlot::NodeInstance):
 * a template is UBehaviorTreeManager's copy of the asset's node, shared by every component running that tree.
 * Scripts must not write to a template; a write changes the tree for every component running it.
 * A template is also what GetNodeInstance takes; per-run state of nodes that create a node instance is reached through it,
 * and for nodes that create none it hands the shared template back.
 */
UCLASS(MinimalAPI)
class UBehaviorTreeInspectionSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * Behavior Tree components of a world that have a tree instance on their stack.
	 * @param WorldContextObject the world, or any object living in it; raises when null or outside any world
	 * @param FilterTree when set, only components with this tree at some depth of their stack
	 * @return the running components; empty in worlds without an AI system
	 */
	UFUNCTION(meta = (PythonCallable, WorldContext = "WorldContextObject"), Category = "BehaviorTree")
	static UE_API TArray<UBehaviorTreeComponent*> GetRunningComponents(const UObject* WorldContextObject, UBehaviorTree* FilterTree = nullptr);

	/**
	 * The asset at the bottom of Component's instance stack, the one StartTree was given.
	 * @param Component a component with a tree instance on its stack; raises otherwise
	 * @return the root tree
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree")
	static UE_API UBehaviorTree* GetRootTree(UBehaviorTreeComponent* Component);

	/**
	 * The asset of the instance Component is executing; the root tree unless a subtree is running.
	 * @param Component a component with a tree instance on its stack; raises otherwise
	 * @return the current tree
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree")
	static UE_API UBehaviorTree* GetCurrentTree(UBehaviorTreeComponent* Component);

	/**
	 * Template of the node the current instance is executing.
	 * @param Component a component with a tree instance on its stack; raises otherwise
	 * @return the active node's template, shared by every component running the tree (do not write to it);
	 *         null while the instance has no active node
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree")
	static UE_API UBTNode* GetActiveNode(UBehaviorTreeComponent* Component);

	/**
	 * The per-run object of a node on Component.
	 * @param Component a component with a tree instance on its stack; raises otherwise
	 * @param TemplateNode a node of a tree template on that stack, as GetActiveNode and GetInstanceStack return them;
	 *        raises when null or elsewhere, which includes the asset's own nodes
	 * @param InstanceIndex the stack position to read when the template's tree is on the stack more than once (one
	 *        asset pushed at two depths shares one template); negative resolves it: the active instance when
	 *        TemplateNode is its active node, else raising when it is ambiguous
	 * @return the node instance when the node class creates one, else TemplateNode itself, the shared template (do not write to it);
	 *         raises when the class creates one and the chosen instance holds none for the node
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree")
	static UE_API UBTNode* GetNodeInstance(UBehaviorTreeComponent* Component, UBTNode* TemplateNode, int32 InstanceIndex = -1);

	/**
	 * Component's instance stack.
	 * @param Component a component with a tree instance on its stack; raises otherwise
	 * @return one entry per instance, root tree first; the nodes in it are shared templates, do not write to them
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree")
	static UE_API TArray<FBehaviorTreeInstanceInfo> GetInstanceStack(UBehaviorTreeComponent* Component);

	/**
	 * The nodes Component is executing, each with the runtime description its class gives now.
	 * @param Component a component with a tree instance on its stack; raises otherwise
	 * @param Verbosity Basic gives the lines the Gameplay Debugger shows, Detailed the ones the Visual Logger records
	 * @return per instance, root tree first: the chain from the instance root to its active node (ActivePath),
	 *         then its active decorators and services (AuxNode), then its parallel tasks (ParallelTask);
	 *         Node is the shared template, do not write to it
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree")
	static UE_API TArray<FBehaviorTreeNodeRuntimeInfo> DescribeActiveNodes(UBehaviorTreeComponent* Component
		, EBehaviorTreeDescriptionVerbosity Verbosity = EBehaviorTreeDescriptionVerbosity::Detailed);

	/**
	 * Everything Component shows at this moment.
	 * @param Component a component with a tree instance on its stack; raises otherwise
	 * @param Verbosity as for DescribeActiveNodes
	 * @return the instance stack, the described nodes, the blackboard values and the world time;
	 *         the nodes in it are shared templates, do not write to them
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree")
	static UE_API FBehaviorTreeRuntimeSnapshot DescribeRunningTree(UBehaviorTreeComponent* Component
		, EBehaviorTreeDescriptionVerbosity Verbosity = EBehaviorTreeDescriptionVerbosity::Detailed);

	/**
	 * The Run Behavior Dynamic tasks in the trees on Component's stack, with the subtree each runs now.
	 * Tasks in a subtree that has not been pushed are not slots yet, the limit SetDynamicSubtree has too.
	 * @param Component a component with a tree instance on its stack; raises otherwise
	 * @return one entry per task, in tree walk order; empty when no tree on the stack has such a task
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree")
	static UE_API TArray<FBehaviorTreeDynamicSubtreeSlot> GetDynamicSubtreeSlots(UBehaviorTreeComponent* Component);

	/**
	 * Points every slot carrying InjectTag at Subtree, restarting the slot that is executing, by calling the component's
	 * virtual two-argument SetDynamicSubtree: a component class that overrides either overload (for example, to map the asset
	 * to another tree before injecting) runs its override, and the count below reflects what the override left in the slots.
	 * @param Component a component with a tree instance on its stack; raises otherwise
	 * @param InjectTag tag of the slots to change; raises when invalid or carried by no slot on the stack, naming the tags there
	 * @param Subtree the tree the slots should run; raises when null
	 * @return how many slots run a different tree after the call than before; 0 means every slot carrying the tag already
	 *         ran Subtree (or the override changed nothing)
	 */
	UFUNCTION(meta = (PythonCallable), Category = "BehaviorTree")
	static UE_API int32 InjectDynamicSubtree(UBehaviorTreeComponent* Component, FGameplayTag InjectTag, UBehaviorTree* Subtree);
};

#undef UE_API
