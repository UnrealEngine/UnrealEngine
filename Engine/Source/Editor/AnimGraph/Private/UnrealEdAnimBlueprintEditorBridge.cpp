// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Implementation of UnrealEd's IAnimBlueprintEditorBridge, registered on AnimGraph module load so that
// UnrealEd and Kismet can reach anim-blueprint editor functionality without linking this module.

#include "AnimBlueprintEditorBridge.h"

#include "AnimGraphNode_Base.h"
#include "AnimGraphNode_LinkedInputPose.h"
#include "AnimGraphNode_StateMachineBase.h"
#include "AnimStateConduitNode.h"
#include "AnimStateTransitionNode.h"
#include "AnimationBlendSpaceSampleGraph.h"
#include "AnimationCustomTransitionGraph.h"
#include "AnimationGraph.h"
#include "AnimationGraphSchema.h"
#include "AnimationStateGraph.h"
#include "AnimationStateMachineGraph.h"
#include "AnimationStateMachineSchema.h"
#include "AnimationTransitionGraph.h"
#include "AnimationTransitionSchema.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimBlueprintGeneratedClass.h"
#include "AnimationEditorUtils.h"
#include "BlendSpaceGraph.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/PoseWatch.h"
#include "EngineLogs.h"
#include "Factories/AnimBlueprintFactory.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetDebugUtilities.h"
#include "UObject/UObjectGlobals.h"

namespace
{

class FAnimBlueprintEditorBridgeImpl final : public IAnimBlueprintEditorBridge
{
public:
	virtual UEdGraph* CreateAnimationGraph(UBlueprint* InBlueprint, FName GraphName) override
	{
		return FBlueprintEditorUtils::CreateNewGraph(InBlueprint, GraphName, UAnimationGraph::StaticClass(), UAnimationGraphSchema::StaticClass());
	}

	virtual void PromoteInterfaceLinkedInputPoseNodes(UEdGraph* InInterfaceGraph) override
	{
		TArray<UAnimGraphNode_LinkedInputPose*> LinkedInputPoseNodes;
		InInterfaceGraph->GetNodesOfClass(LinkedInputPoseNodes);
		for (UAnimGraphNode_LinkedInputPose* LinkedInputPoseNode : LinkedInputPoseNodes)
		{
			LinkedInputPoseNode->PromoteFromInterfaceOverride();
		}
	}

	virtual void ConformAnimLayersByGuid(const UAnimBlueprint* InAnimBlueprint, const FBPInterfaceDescription& CurrentInterfaceDesc) override
	{
		UAnimationGraphSchema::ConformAnimLayersByGuid(InAnimBlueprint, CurrentInterfaceDesc);
	}

	virtual void ConformAnimGraphToInterface(UBlueprint* InBlueprint, UEdGraph& InGraph, UFunction* InFunction) override
	{
		UAnimationGraphSchema::ConformAnimGraphToInterface(InBlueprint, InGraph, InFunction);
	}

	virtual void UpdateOutOfDateAnimBlueprint(UAnimBlueprint* InAnimBlueprint) override
	{
		// Ensure all transition graphs have the correct schema
		TArray<UAnimStateTransitionNode*> TransitionNodes;
		FBlueprintEditorUtils::GetAllNodesOfClass<UAnimStateTransitionNode>(InAnimBlueprint, /*out*/ TransitionNodes);
		for (UAnimStateTransitionNode* Node : TransitionNodes)
		{
			UEdGraph* TestGraph = Node->BoundGraph;
			if (TestGraph->Schema == UAnimationGraphSchema::StaticClass())
			{
				TestGraph->Schema = UAnimationTransitionSchema::StaticClass();
			}
		}

		// Handle a reparented anim blueprint that either needs or no longer needs an anim graph
		if(InAnimBlueprint->BlueprintType != BPTYPE_Interface)
		{
			if (UAnimBlueprint::FindRootAnimBlueprint(InAnimBlueprint) == nullptr)
			{
				// Add an anim graph if not present
				if (FindObject<UEdGraph>(InAnimBlueprint, *(UEdGraphSchema_K2::GN_AnimGraph.ToString())) == nullptr)
				{
					UEdGraph* NewGraph = FBlueprintEditorUtils::CreateNewGraph(InAnimBlueprint, UEdGraphSchema_K2::GN_AnimGraph, UAnimationGraph::StaticClass(), UAnimationGraphSchema::StaticClass());
					FBlueprintEditorUtils::AddDomainSpecificGraph(InAnimBlueprint, NewGraph);
					InAnimBlueprint->LastEditedDocuments.Add(NewGraph);
					NewGraph->bAllowDeletion = false;
				}
			}
			else
			{
				// Remove an anim graph if present
				for (int32 i = 0; i < InAnimBlueprint->FunctionGraphs.Num(); ++i)
				{
					UEdGraph* FuncGraph = InAnimBlueprint->FunctionGraphs[i];
					if ((FuncGraph != nullptr) && (FuncGraph->GetFName() == UEdGraphSchema_K2::GN_AnimGraph))
					{
						UE_LOGF(LogBlueprint, Log, "!!! Removing AnimGraph from %ls, because it has a parent anim blueprint that defines the AnimGraph", *InAnimBlueprint->GetPathName());
						InAnimBlueprint->FunctionGraphs.RemoveAt(i);
						break;
					}
				}
			}
		}
	}

	virtual void SetAnimationGraphLayerGroup(UEdGraph* InGraph, const FText& InGroupName) override
	{
		UAnimationGraphSchema::SetAnimationGraphLayerGroup(InGraph, InGroupName);
	}

	virtual bool IsAnimationGraph(const UEdGraph* InGraph) override
	{
		return InGraph->IsA<UAnimationGraph>();
	}

	virtual EAnimBlueprintGraphKind GetGraphKind(const UEdGraph* InGraph) override
	{
		if (InGraph == nullptr)
		{
			return EAnimBlueprintGraphKind::None;
		}
		if (InGraph->IsA<UAnimationStateMachineGraph>())
		{
			return EAnimBlueprintGraphKind::StateMachine;
		}
		if (InGraph->IsA<UAnimationStateGraph>())
		{
			return EAnimBlueprintGraphKind::State;
		}
		if (InGraph->IsA<UAnimationTransitionGraph>())
		{
			const UObject* GraphOuter = InGraph->GetOuter();
			return (GraphOuter != nullptr && GraphOuter->IsA<UAnimStateConduitNode>()) ? EAnimBlueprintGraphKind::Conduit : EAnimBlueprintGraphKind::TransitionRule;
		}
		if (InGraph->IsA<UBlendSpaceGraph>())
		{
			return EAnimBlueprintGraphKind::BlendSpace;
		}
		if (InGraph->IsA<UAnimationBlendSpaceSampleGraph>())
		{
			return EAnimBlueprintGraphKind::BlendSpaceSample;
		}
		if (InGraph->IsA<UAnimationCustomTransitionGraph>())
		{
			return EAnimBlueprintGraphKind::CustomTransition;
		}
		if (InGraph->IsA<UAnimationGraph>())
		{
			return EAnimBlueprintGraphKind::AnimGraph;
		}
		return EAnimBlueprintGraphKind::None;
	}

	virtual bool IsAnimBlueprintGraphSchemaClass(const UClass* InSchemaClass) override
	{
		return InSchemaClass->IsChildOf(UAnimationGraphSchema::StaticClass()) || (InSchemaClass == UAnimationStateMachineSchema::StaticClass());
	}

	virtual bool IsAnimationStateMachineSchema(const UEdGraphSchema* InSchema) override
	{
		return Cast<UAnimationStateMachineSchema>(InSchema) != nullptr;
	}

	virtual TOptional<bool> CanWatchAnimGraphPin(const UBlueprint* InBlueprint, const UEdGraphPin* InPin, const TArray<FName>& InPathToProperty) override
	{
		const UEdGraphNode* Node = InPin->GetOwningNode();
		const UAnimationGraphSchema* AnimationGraphSchema = Cast<UAnimationGraphSchema>(Node->GetSchema());
		if (AnimationGraphSchema == nullptr)
		{
			return TOptional<bool>();
		}

		// Anim graphs need to respect whether they have a binding as they are effectively unlinked
		bool bHasBinding = false;

		if (UAnimGraphNode_Base* AnimGraphNode = Cast<UAnimGraphNode_Base>(InPin->GetOwningNode()))
		{
			if(AnimGraphNode->HasBinding(InPin->GetFName()))
			{
				bHasBinding = true;
			}
		}

		// We allow input pins to be watched only if they have bindings, otherwise we need to follow to output pins
		const bool bNotAnInputOrBound = (InPin->Direction != EGPD_Input) || bHasBinding;

		return !AnimationGraphSchema->IsMetaPin(*InPin) && bNotAnInputOrBound && !FKismetDebugUtilities::IsPinBeingWatched(InBlueprint, InPin, InPathToProperty);
	}

	virtual const UEdGraphNode* GetAnimGraphNode(const UEdGraphNode* InNode) override
	{
		return Cast<UAnimGraphNode_Base>(InNode);
	}

	virtual bool GetStateMachineDuplicationNode(const UEdGraph* InGraph, UEdGraphNode*& OutOwnerNode) override
	{
		if (const UAnimationStateMachineGraph* StateMachineGraph = Cast<UAnimationStateMachineGraph>(InGraph))
		{
			OutOwnerNode = StateMachineGraph->OwnerAnimGraphNode.Get();
			return true;
		}
		return false;
	}

	virtual void RemovePoseWatch(UPoseWatch* PoseWatch, UAnimBlueprint* AnimBlueprintIfKnown) override
	{
		if (UAnimGraphNode_Base* TargetNode = Cast<UAnimGraphNode_Base>(PoseWatch->Node))
		{
			UAnimBlueprint* AnimBlueprint = AnimBlueprintIfKnown ? AnimBlueprintIfKnown : Cast<UAnimBlueprint>(FBlueprintEditorUtils::FindBlueprintForNode(TargetNode));
			if (AnimBlueprint)
			{
				AnimBlueprint->PoseWatches.Remove(PoseWatch);
				if (UAnimBlueprintGeneratedClass* AnimBPGenClass = AnimBlueprint->GetAnimBlueprintGeneratedClass())
				{
					int32 LinkID = AnimBPGenClass->GetLinkIDForNode<FAnimNode_Base>(Cast<UAnimGraphNode_Base>(PoseWatch->Node));
					AnimBPGenClass->GetAnimBlueprintDebugData().RemovePoseWatch(LinkID);
					AnimationEditorUtils::OnPoseWatchesChanged().Broadcast(AnimBlueprint, TargetNode);
				}
			}
		}
	}

	virtual UFactory* CreateAnimBlueprintFactory(USkeleton* InTargetSkeleton, USkeletalMesh* InPreviewSkeletalMesh) override
	{
		UAnimBlueprintFactory* Factory = NewObject<UAnimBlueprintFactory>();
		Factory->TargetSkeleton = InTargetSkeleton;
		Factory->PreviewSkeletalMesh = InPreviewSkeletalMesh;
		return Factory;
	}
};

FAnimBlueprintEditorBridgeImpl GAnimBlueprintEditorBridgeImpl;

// Self-registering so that any load of the AnimGraph module makes the bridge available
struct FAnimBlueprintEditorBridgeRegistrar
{
	FAnimBlueprintEditorBridgeRegistrar() { SetAnimBlueprintEditorBridge(&GAnimBlueprintEditorBridgeImpl); }
	~FAnimBlueprintEditorBridgeRegistrar() { SetAnimBlueprintEditorBridge(nullptr); }
} GAnimBlueprintEditorBridgeRegistrar_Instance;

} // anonymous namespace
