// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/BehaviorTreeInspectionSubsystem.h"

#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BehaviorTreeComponent.h"
#include "BehaviorTree/BehaviorTreeManager.h"
#include "BehaviorTree/BehaviorTreeTypes.h"
#include "BehaviorTree/BlackboardComponent.h"
#include "BehaviorTree/BTAuxiliaryNode.h"
#include "BehaviorTree/BTNode.h"
#include "BehaviorTree/BTTaskNode.h"
#include "BehaviorTree/Tasks/BTTask_RunBehaviorDynamic.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Scripting/BehaviorTreeScriptingPrivate.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BehaviorTreeInspectionSubsystem)

static_assert(static_cast<uint8>(EBehaviorTreeActiveNodeType::Composite) == EBTActiveNode::Composite
	&& static_cast<uint8>(EBehaviorTreeActiveNodeType::ActiveTask) == EBTActiveNode::ActiveTask
	&& static_cast<uint8>(EBehaviorTreeActiveNodeType::AbortingTask) == EBTActiveNode::AbortingTask
	&& static_cast<uint8>(EBehaviorTreeActiveNodeType::InactiveTask) == EBTActiveNode::InactiveTask
	, "EBehaviorTreeActiveNodeType mirrors EBTActiveNode value for value");
static_assert(static_cast<uint8>(EBehaviorTreeDescriptionVerbosity::Basic) == EBTDescriptionVerbosity::Basic
	&& static_cast<uint8>(EBehaviorTreeDescriptionVerbosity::Detailed) == EBTDescriptionVerbosity::Detailed
	, "EBehaviorTreeDescriptionVerbosity mirrors EBTDescriptionVerbosity value for value");

namespace UE::BehaviorTreeInspection::Private
{
	using UE::BehaviorTreeScripting::Private::Raise;

	EBehaviorTreeActiveNodeType ToScriptEnum(EBTActiveNode::Type Type)
	{
		return static_cast<EBehaviorTreeActiveNodeType>(Type);
	}

	EBTDescriptionVerbosity::Type ToNativeEnum(EBehaviorTreeDescriptionVerbosity Verbosity)
	{
		return static_cast<EBTDescriptionVerbosity::Type>(Verbosity);
	}

	// Template nodes are the manager's shared copies; the component hands them out const because per-run state lives in node memory.
	// Script reflection has no const object pointers, so the inspection results carry them mutable.
	template<typename NodeType>
	NodeType* ToScriptNode(const NodeType* Node)
	{
		return const_cast<NodeType*>(Node);
	}

	// The instance stack is reachable only through const views (GetInstanceStack, ForEachChildTask),
	// but GetNodeInstance and GetRuntimeDescription take mutable memory; the memory belongs to a non-const component.
	uint8* GetMutableNodeMemory(const UBTNode& Node, const FBehaviorTreeInstance& Instance)
	{
		return const_cast<uint8*>(Node.GetNodeMemory<uint8>(Instance));
	}

	// Node's memory lives in Instance, which has to be on Component's stack; the description redirects to the node
	// instance itself when the class creates one.
	FBehaviorTreeNodeRuntimeInfo DescribeNode(const UBehaviorTreeComponent& Component, const FBehaviorTreeInstance& Instance, int32 InstanceIndex
		, const UBTNode& Node, EBehaviorTreeRuntimeNodeKind Kind, EBTDescriptionVerbosity::Type Verbosity)
	{
		FBehaviorTreeNodeRuntimeInfo Info;
		Info.InstanceIndex = InstanceIndex;
		Info.Kind = Kind;
		Info.Node = ToScriptNode(&Node);
		uint8* NodeMemory = GetMutableNodeMemory(Node, Instance);
		Info.NodeInstance = Node.HasInstance() ? Node.GetNodeInstance(Component, NodeMemory) : Info.Node.Get();
		Info.ExecutionIndex = Node.GetExecutionIndex();
		Info.NodeName = Node.GetNodeName();
		Info.RuntimeDescription = Node.GetRuntimeDescription(Component, NodeMemory, Verbosity);
		// the same object GetRuntimeDescription consulted; a time-based value can differ between the two reads
		if (Info.NodeInstance)
		{
			Info.NodeInstance->DescribeRuntimeValues(Component, NodeMemory, Verbosity, Info.RuntimeValues);
		}
		return Info;
	}

	// Null, being destroyed, or no tree instance on the stack all raise; a paused component passes.
	bool CheckStarted(const UBehaviorTreeComponent* Component)
	{
		if (!Component)
		{
			Raise(TEXT("Component is null."));
			return false;
		}
		if (!IsValid(Component))
		{
			Raise(FString::Printf(TEXT("%s is being destroyed."), *Component->GetPathName()));
			return false;
		}
		if (!Component->TreeHasBeenStarted())
		{
			Raise(FString::Printf(
				TEXT("%s has no tree instance on the stack (not started, stopped, start pending, or failed to start).")
				, *Component->GetPathName()));
			return false;
		}
		return true;
	}

	// The subtree a Run Behavior Dynamic node instance runs now: the asset last injected, null when cleared, and the default
	// from instance creation until the first injection. BehaviorAsset is protected and has no getter, so it is read through
	// the property.
	UBehaviorTree* GetInjectedBehaviorAsset(const UBTTask_RunBehaviorDynamic& NodeInstance)
	{
		static const FObjectProperty* AssetProperty
			= CastFieldChecked<FObjectProperty>(UBTTask_RunBehaviorDynamic::StaticClass()->FindPropertyByName(TEXT("BehaviorAsset")));
		return Cast<UBehaviorTree>(AssetProperty->GetObjectPropertyValue_InContainer(&NodeInstance));
	}

	// The walk SetDynamicSubtree does, reading the current subtree off the task's node instance.
	TArray<FBehaviorTreeDynamicSubtreeSlot> CollectDynamicSubtreeSlots(UBehaviorTreeComponent& Component)
	{
		TArray<FBehaviorTreeDynamicSubtreeSlot> Slots;
		Component.ForEachChildTask([&Component, &Slots](UBTTaskNode& Task, const FBehaviorTreeInstance& Instance, int32 InstanceIndex)
		{
			const UBTTask_RunBehaviorDynamic* Template = Cast<UBTTask_RunBehaviorDynamic>(&Task);
			if (!Template)
			{
				return;
			}
			uint8* NodeMemory = GetMutableNodeMemory(*Template, Instance);
			UBTTask_RunBehaviorDynamic* NodeInstance = Cast<UBTTask_RunBehaviorDynamic>(Template->GetNodeInstance(Component, NodeMemory));
			FBehaviorTreeDynamicSubtreeSlot& Slot = Slots.AddDefaulted_GetRef();
			Slot.InjectionTag = Template->GetInjectionTag();
			Slot.NodeInstance = NodeInstance;
			Slot.DefaultTree = Template->GetDefaultBehaviorAsset();
			Slot.CurrentTree = NodeInstance ? GetInjectedBehaviorAsset(*NodeInstance) : Template->GetDefaultBehaviorAsset();
			Slot.InstanceIndex = InstanceIndex;
		});
		return Slots;
	}

	bool StackHoldsTree(const UBehaviorTreeComponent& Component, const UBehaviorTree& Tree)
	{
		for (int32 Index = 0; Index < Component.GetInstanceStack().Num(); ++Index)
		{
			if (Component.GetInstanceTree(Index) == &Tree)
			{
				return true;
			}
		}
		return false;
	}
}

TArray<UBehaviorTreeComponent*> UBehaviorTreeInspectionSubsystem::GetRunningComponents(const UObject* WorldContextObject, UBehaviorTree* FilterTree)
{
	using namespace UE::BehaviorTreeInspection::Private;
	TArray<UBehaviorTreeComponent*> Components;
	if (!WorldContextObject)
	{
		Raise(TEXT("WorldContextObject is null."));
		return Components;
	}
	UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
	if (!World)
	{
		Raise(FString::Printf(TEXT("%s is not in a world."), *WorldContextObject->GetPathName()));
		return Components;
	}
	// no AI system (WorldSettings.bEnableAISystem false) means no manager and no running trees
	const UBehaviorTreeManager* Manager = UBehaviorTreeManager::GetCurrent(World);
	if (!Manager)
	{
		return Components;
	}
	for (UBehaviorTreeComponent* Component : Manager->GetActiveComponents())
	{
		if (IsValid(Component) && Component->TreeHasBeenStarted() && (!FilterTree || StackHoldsTree(*Component, *FilterTree)))
		{
			Components.Add(Component);
		}
	}
	return Components;
}

UBehaviorTree* UBehaviorTreeInspectionSubsystem::GetRootTree(UBehaviorTreeComponent* Component)
{
	return UE::BehaviorTreeInspection::Private::CheckStarted(Component) ? Component->GetRootTree() : nullptr;
}

UBehaviorTree* UBehaviorTreeInspectionSubsystem::GetCurrentTree(UBehaviorTreeComponent* Component)
{
	return UE::BehaviorTreeInspection::Private::CheckStarted(Component) ? Component->GetCurrentTree() : nullptr;
}

UBTNode* UBehaviorTreeInspectionSubsystem::GetActiveNode(UBehaviorTreeComponent* Component)
{
	using namespace UE::BehaviorTreeInspection::Private;
	return CheckStarted(Component) ? ToScriptNode(Component->GetActiveNode()) : nullptr;
}

UBTNode* UBehaviorTreeInspectionSubsystem::GetNodeInstance(UBehaviorTreeComponent* Component, UBTNode* TemplateNode, int32 InstanceIndex)
{
	using namespace UE::BehaviorTreeInspection::Private;
	if (!CheckStarted(Component))
	{
		return nullptr;
	}
	if (!TemplateNode)
	{
		Raise(TEXT("TemplateNode is null."));
		return nullptr;
	}
	// instances of one asset share a template, so the template's root may head more than one stack entry
	const UBTNode* TemplateRoot = TemplateNode;
	while (TemplateRoot->GetParentNode())
	{
		TemplateRoot = TemplateRoot->GetParentNode();
	}
	TArray<int32> Occurrences;
	const TConstArrayView<FBehaviorTreeInstance> Instances = Component->GetInstanceStack();
	for (int32 Index = 0; Index < Instances.Num(); ++Index)
	{
		if (Instances[Index].RootNode == TemplateRoot)
		{
			Occurrences.Add(Index);
		}
	}
	if (Occurrences.IsEmpty())
	{
		Raise(FString::Printf(TEXT("%s is not in a tree on the stack of %s.")
			, *TemplateNode->GetPathName(), *Component->GetPathName()));
		return nullptr;
	}
	if (InstanceIndex < 0)
	{
		if (Occurrences.Num() > 1 && Instances[Component->GetActiveInstanceIdx()].ActiveNode == TemplateNode)
		{
			InstanceIndex = Component->GetActiveInstanceIdx();
		}
		else if (Occurrences.Num() > 1)
		{
			Raise(FString::Printf(TEXT("%s is in a tree that is on the stack of %s %d times (instances %d to %d); pass InstanceIndex.")
				, *TemplateNode->GetPathName(), *Component->GetPathName(), Occurrences.Num(), Occurrences[0], Occurrences.Last()));
			return nullptr;
		}
		else
		{
			InstanceIndex = Occurrences[0];
		}
	}
	else if (!Occurrences.Contains(InstanceIndex))
	{
		Raise(FString::Printf(TEXT("Instance %d of %s does not run the tree %s belongs to.")
			, InstanceIndex, *Component->GetPathName(), *TemplateNode->GetPathName()));
		return nullptr;
	}
	if (!TemplateNode->HasInstance())
	{
		return TemplateNode;
	}
	UBTNode* Instance = TemplateNode->GetNodeInstance(*Component, Component->GetNodeMemory(TemplateNode, InstanceIndex));
	if (!Instance)
	{
		Raise(FString::Printf(TEXT("%s creates a node instance but instance %d of %s holds none for it.")
			, *TemplateNode->GetPathName(), InstanceIndex, *Component->GetPathName()));
	}
	return Instance;
}

TArray<FBehaviorTreeInstanceInfo> UBehaviorTreeInspectionSubsystem::GetInstanceStack(UBehaviorTreeComponent* Component)
{
	using namespace UE::BehaviorTreeInspection::Private;
	TArray<FBehaviorTreeInstanceInfo> Stack;
	if (!CheckStarted(Component))
	{
		return Stack;
	}
	const TConstArrayView<FBehaviorTreeInstance> Instances = Component->GetInstanceStack();
	Stack.Reserve(Instances.Num());
	for (int32 Index = 0; Index < Instances.Num(); ++Index)
	{
		const FBehaviorTreeInstance& Instance = Instances[Index];
		FBehaviorTreeInstanceInfo& Info = Stack.AddDefaulted_GetRef();
		Info.Tree = Component->GetInstanceTree(Index);
		Info.ActiveNode = Instance.ActiveNode;
		Info.ActiveNodeType = ToScriptEnum(Instance.ActiveNodeType);
		Info.ActiveAuxNodes = Instance.ActiveAuxNodes;
		Info.ParallelTasks.Reserve(Instance.ParallelTasks.Num());
		for (const FBehaviorTreeParallelTask& Task : Instance.ParallelTasks)
		{
			if (Task.Status == EBTTaskStatus::Active)
			{
				Info.ParallelTasks.Add(ToScriptNode(Task.TaskNode.Get()));
			}
		}
	}
	return Stack;
}

TArray<FBehaviorTreeNodeRuntimeInfo> UBehaviorTreeInspectionSubsystem::DescribeActiveNodes(
	UBehaviorTreeComponent* Component, EBehaviorTreeDescriptionVerbosity Verbosity)
{
	using namespace UE::BehaviorTreeInspection::Private;
	TArray<FBehaviorTreeNodeRuntimeInfo> Nodes;
	if (!CheckStarted(Component))
	{
		return Nodes;
	}
	const EBTDescriptionVerbosity::Type NativeVerbosity = ToNativeEnum(Verbosity);
	const TConstArrayView<FBehaviorTreeInstance> Instances = Component->GetInstanceStack();
	for (int32 Index = 0; Index < Instances.Num(); ++Index)
	{
		const FBehaviorTreeInstance& Instance = Instances[Index];
		TArray<const UBTNode*> ActivePath;
		for (const UBTNode* Node = Instance.ActiveNode; Node; Node = Node->GetParentNode())
		{
			ActivePath.Insert(Node, 0);
		}
		for (const UBTNode* Node : ActivePath)
		{
			Nodes.Add(DescribeNode(*Component, Instance, Index, *Node, EBehaviorTreeRuntimeNodeKind::ActivePath, NativeVerbosity));
		}
		for (const UBTAuxiliaryNode* AuxNode : Instance.ActiveAuxNodes)
		{
			if (AuxNode)
			{
				Nodes.Add(DescribeNode(*Component, Instance, Index, *AuxNode, EBehaviorTreeRuntimeNodeKind::AuxNode, NativeVerbosity));
			}
		}
		for (const FBehaviorTreeParallelTask& Task : Instance.ParallelTasks)
		{
			if (Task.TaskNode && Task.Status == EBTTaskStatus::Active)
			{
				Nodes.Add(DescribeNode(*Component, Instance, Index, *Task.TaskNode, EBehaviorTreeRuntimeNodeKind::ParallelTask, NativeVerbosity));
			}
		}
	}
	return Nodes;
}

FBehaviorTreeRuntimeSnapshot UBehaviorTreeInspectionSubsystem::DescribeRunningTree(
	UBehaviorTreeComponent* Component, EBehaviorTreeDescriptionVerbosity Verbosity)
{
	using namespace UE::BehaviorTreeInspection::Private;
	FBehaviorTreeRuntimeSnapshot Snapshot;
	if (!CheckStarted(Component))
	{
		return Snapshot;
	}
	Snapshot.Instances = GetInstanceStack(Component);
	Snapshot.ActiveNodes = DescribeActiveNodes(Component, Verbosity);
	if (const UBlackboardComponent* Blackboard = Component->GetBlackboardComponent())
	{
		const int32 NumKeys = Blackboard->GetNumKeys();
		Snapshot.BlackboardValues.Reserve(NumKeys);
		for (int32 KeyIndex = 0; KeyIndex < NumKeys; ++KeyIndex)
		{
			const FBlackboard::FKey KeyID(KeyIndex);
			FBlackboardValueDescription& Value = Snapshot.BlackboardValues.AddDefaulted_GetRef();
			Value.Key = Blackboard->GetKeyName(KeyID);
			Value.Value = Blackboard->DescribeKeyValue(KeyID, EBlackboardDescription::OnlyValue);
		}
	}
	const UWorld* World = Component->GetWorld();
	Snapshot.WorldTime = World ? World->GetTimeSeconds() : 0.0;
	return Snapshot;
}

TArray<FBehaviorTreeDynamicSubtreeSlot> UBehaviorTreeInspectionSubsystem::GetDynamicSubtreeSlots(UBehaviorTreeComponent* Component)
{
	using namespace UE::BehaviorTreeInspection::Private;
	return CheckStarted(Component) ? CollectDynamicSubtreeSlots(*Component) : TArray<FBehaviorTreeDynamicSubtreeSlot>();
}

int32 UBehaviorTreeInspectionSubsystem::InjectDynamicSubtree(UBehaviorTreeComponent* Component, FGameplayTag InjectTag, UBehaviorTree* Subtree)
{
	using namespace UE::BehaviorTreeInspection::Private;
	if (!CheckStarted(Component))
	{
		return 0;
	}
	if (!InjectTag.IsValid())
	{
		Raise(TEXT("InjectTag is not a valid gameplay tag."));
		return 0;
	}
	if (!Subtree)
	{
		Raise(TEXT("Subtree is null."));
		return 0;
	}
	// SetDynamicSubtree reports nothing, so the slots are read before and after it and paired by index: the base
	// implementation does not change the stack itself (a restart it requests runs on the next execution update), and an
	// override that pushed or popped an instance synchronously would pair unrelated slots
	const TArray<FBehaviorTreeDynamicSubtreeSlot> Before = CollectDynamicSubtreeSlots(*Component);
	int32 MatchedSlots = 0;
	for (const FBehaviorTreeDynamicSubtreeSlot& Slot : Before)
	{
		if (Slot.InjectionTag == InjectTag)
		{
			++MatchedSlots;
		}
	}
	if (MatchedSlots == 0)
	{
		TArray<FString> Tags;
		for (const FBehaviorTreeDynamicSubtreeSlot& Slot : Before)
		{
			Tags.AddUnique(Slot.InjectionTag.ToString());
		}
		const FString TagNames = Tags.IsEmpty() ? FString(TEXT("none")) : FString::Join(Tags, TEXT(", "));
		Raise(FString::Printf(TEXT("No Run Behavior Dynamic task on the stack of %s carries the tag %s; tags present: %s.")
			, *Component->GetPathName(), *InjectTag.ToString(), *TagNames));
		return 0;
	}
	// the two-argument overload forwards to the three-argument one, so an override of either runs
	Component->SetDynamicSubtree(InjectTag, Subtree);
	const TArray<FBehaviorTreeDynamicSubtreeSlot> After = CollectDynamicSubtreeSlots(*Component);
	int32 ChangedSlots = 0;
	for (int32 Index = 0; Index < FMath::Min(Before.Num(), After.Num()); ++Index)
	{
		if (Before[Index].CurrentTree != After[Index].CurrentTree)
		{
			++ChangedSlots;
		}
	}
	return ChangedSlots;
}
