// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimNode/UAFStateTreeNode.h"

#include "AnimNextStateTreeSchema.h"
#include "StateTreeExecutionContext.h"
#include "UAFStateTreeNodeContext.h"
#include "Script/UAFRigVMComponent.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/StructuredLog.h"
#include "Misc/ScopeExit.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodeCore/UAFAssetTraceInfo.h"
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"
#include "UAF/AnimNodes/UAFNullPoseNode.h"
#include "UAF/AnimNodes/UAFPrimeInstanceNode.h"
#include "UAF/AnimNodes/UAFSimpleTransitionNode.h"
#include "UAF/AnimNodeCore/UAFGraphFactoryAssetAnimNodeFactory.h"
#include "ObjectTrace.h"

#if ENABLE_ANIM_DEBUG 
#include "Debugger/StateTreeRuntimeValidation.h"
#endif // ENABLE_ANIM_DEBUG

namespace UE::UAF::StateTree
{
	
FUAFStateTreeNode::FUAFStateTreeNode(FUAFAnimGraphUpdateContext& Context, const UAnimNextStateTree* InAsset, const FUAFAssetParameterBindings* InParameterBindings)
	: FUAFBlendStackNode(Context)
	, Asset(InAsset)
	, AssetInstance(InAsset, Context.GetVariablesOwner())
{
	InitializeAs<FUAFStateTreeNode>(Context);

	// The state tree reads its parameters when it starts, so they apply first.
	ParameterSource.Initialize(Context, InParameterBindings, AssetInstance);

	// A state can reference this state tree, and building it inside itself would recurse without end. Without a state
	// tree to run, this node outputs a null pose.
	StateTree = Asset && Context.CanUseAsset(Asset) ? Asset->StateTree : nullptr;

	if (StateTree)
	{
		// Initialize inside our variable scope
		Context.PushVariablesOwner(&AssetInstance);
		ON_SCOPE_EXIT
		{
			Context.PopVariablesOwner();
		};

		// An Asset Parameter Override above this node must not override the states this tree starts in.
		TUAFScopedTypeGuard<FAssetParameterOverrideScope> BarrierGuard(Context, ParameterSource.GetBarrier());

		UObject* Owner = GetTransientPackage();
#if ENABLE_ANIM_DEBUG 
		Owner = const_cast<UObject*>(Context.GetHostObject());
		// @TODO: Makes unique, but breaks visual logger
		Owner = Owner ? Owner->GetOuter() : Owner;

		if (!Owner)
		{
			return;
		}
#endif // ENABLE_ANIM_DEBUG

		FStateTreeExecutionContext StateTreeExecutionContext(*Owner, *StateTree, InstanceData);
	
		FUAFStateTreeNodeContext UAFStateTreeContext(Context, this);
		StateTreeExecutionContext.SetContextDataByName(UStateTreeAnimNextSchema::AnimStateTreeExecutionContextName, FStateTreeDataView(FUAFStateTreeContext::StaticStruct(), &UAFStateTreeContext));

#if UAF_TRACE_ENABLED
		UAF_TRACE_ANIMNODE(Context, this);
		StateTreeExecutionContext.SetOuterTraceId(GetDebugInstanceId());
#endif

		const FInstancedPropertyBag& StateTreeParameters = StateTree->GetDefaultParameters();
		StateTreeExternalParameters.Reset();

		StateTreeExecutionContext.SetCollectExternalDataCallback(FOnCollectStateTreeExternalData::CreateLambda([this, &UAFStateTreeContext](const FStateTreeExecutionContext& Context, const UStateTree* InStateTree, TArrayView<const FStateTreeExternalDataDesc> ExternalDataDescs, TArrayView<FStateTreeDataView> OutDataViews) -> bool
			{
				for (int32 Index = 0; Index < ExternalDataDescs.Num(); Index++)
				{
					const FStateTreeExternalDataDesc& ItemDesc = ExternalDataDescs[Index];
					if (ItemDesc.Struct != nullptr)
					{
						if (ItemDesc.Struct->IsChildOf(FUAFStateTreeContext::StaticStruct()))
						{
							OutDataViews[Index] = FStateTreeDataView(FUAFStateTreeContext::StaticStruct(), reinterpret_cast<uint8*>(&UAFStateTreeContext));
						}
					}
				}

				return true;
			}));

		if (StateTreeExecutionContext.IsValid())
		{
			StateTreeExecutionContext.Start(); // todo: call Stop in destructor?
		}

		// A decision no creation used belongs to a state that was not entered
		PendingPrimedInstances.Reset();
	}
}

void FUAFStateTreeNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
{
	SCOPED_NAMED_EVENT(Controller_Update_StateTree, FColor::Blue);

	// Bound parameters track their sources every update, and constants were applied once on creation.
	// Sources resolve against the enclosing variables owner, so this runs before this node pushes its own asset instance.
	ParameterSource.Update(Context, AssetInstance);

	Context.PushVariablesOwner(&AssetInstance);
	Context.PushScoped(ParameterSource.GetBarrier());

	FUAFBlendStackNode::PreUpdate(Context);

	// Trace the asset on the node, and an AssetInfo line to show up in the AssetInfo tracks
	UAF_TRACE_ANIM_VALUE(Context.GetDebugContext(), GetDebugInstanceId(), "Asset", FConstStructView::Make(FUAFAssetTraceInfo(StateTree)));
	UAF_TRACE_ASSETINFO(Context, GetDebugInstanceId(), StateTree, Context.GetTotalWeight(), "Asset");

	if (StateTree)
	{
		UObject* Owner = GetTransientPackage();
#if ENABLE_ANIM_DEBUG 
		Owner = const_cast<UObject*>(Context.GetHostObject());
		// @TODO: Makes unique, but breaks visual logger
		Owner = Owner ? Owner->GetOuter() : Owner;

		if (!Owner)
		{
			Owner = GetTransientPackage();
		}
#endif // ENABLE_ANIM_DEBUG 
	
		FStateTreeExecutionContext StateTreeExecutionContext(*Owner, *StateTree, InstanceData);
	
		if (StateTreeExecutionContext.GetLastTickStatus() != EStateTreeRunStatus::Failed)
		{
			FUAFStateTreeNodeContext UAFStateTreeContext(Context, this);
			StateTreeExecutionContext.SetContextDataByName(UStateTreeAnimNextSchema::AnimStateTreeExecutionContextName, FStateTreeDataView(FUAFStateTreeContext::StaticStruct(), reinterpret_cast<uint8*>(&UAFStateTreeContext)));
			StateTreeExecutionContext.SetExternalGlobalParameters(&StateTreeExternalParameters);
#if OBJECT_TRACE_ENABLED
			StateTreeExecutionContext.SetOuterTraceId(FObjectTrace::GetObjectId(Owner)); // todo setting outer id to outer object for now
#endif
			StateTreeExecutionContext.SetCollectExternalDataCallback(FOnCollectStateTreeExternalData::CreateLambda([this, &UAFStateTreeContext]( const FStateTreeExecutionContext& Context, const UStateTree* InStateTree, TArrayView<const FStateTreeExternalDataDesc> ExternalDataDescs, TArrayView<FStateTreeDataView> OutDataViews) -> bool
			{
				for (int32 Index = 0; Index < ExternalDataDescs.Num(); Index++)
				{
					const FStateTreeExternalDataDesc& ItemDesc = ExternalDataDescs[Index];
					if (ItemDesc.Struct != nullptr)
					{
					   if (ItemDesc.Struct->IsChildOf(FUAFStateTreeContext::StaticStruct()))
					   {
						   OutDataViews[Index] = FStateTreeDataView(FUAFStateTreeContext::StaticStruct(), reinterpret_cast<uint8*>(&UAFStateTreeContext));
					   }
				   }
			   }
		
			   return true;
		   }));

			StateTreeExecutionContext.Tick(Context.GetDeltaTime());

			// A decision no creation used belongs to a state that was not entered
			PendingPrimedInstances.Reset();
		}
	}

	ValidateSingleChild();
}

void FUAFStateTreeNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
{
	FUAFBlendStackNode::PostUpdate(Context);

	Context.PopScoped(ParameterSource.GetBarrier());
	Context.PopVariablesOwner();
}

void FUAFStateTreeNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
{
	FUAFStateTreeNode* That = static_cast<FUAFStateTreeNode*>(This);
	Collector.AddReferencedObject(That->Asset);
	Collector.AddReferencedObject(That->StateTree);
	Collector.AddPropertyReferencesWithStructARO(FUAFAssetInstance::StaticStruct(), &That->AssetInstance);
}
	
void FUAFStateTreeNode::BlendTo(FUAFAnimGraphUpdateContext& Context, const FUAFAnimNodeDesc* NodeDesc, const FUAFTransitionDesc* TransitionBlend)
{
	FUAFAnimNodePtr TargetInstance;
	const int32 PendingIndex = PendingPrimedInstances.IndexOfByPredicate([NodeDesc](const FPendingPrimedInstance& Pending) { return Pending.NodeDesc == NodeDesc; });
	if (PendingIndex != INDEX_NONE)
	{
		// The descriptors consume what was primed for them, then the temporary node goes away
		FUAFAnimNodePtr PrimeInstanceNode = MoveTemp(PendingPrimedInstances[PendingIndex].PrimeInstanceNode);
		PendingPrimedInstances.RemoveAtSwap(PendingIndex, EAllowShrinking::No);
		TargetInstance = static_cast<FUAFPrimeInstanceNode*>(PrimeInstanceNode.GetReference())->CreatePrimedInstance(Context, *NodeDesc);
	}
	else
	{
		TargetInstance = NodeDesc->CreateInstance(Context);
	}
	TransitionTo(Context, TargetInstance,  TransitionBlend);
}

bool FUAFStateTreeNode::PrimeAnimNodeInstance(FUAFAnimGraphUpdateContext& Context, const FUAFAnimNodeDesc& NodeDesc, bool& bOutSupported)
{
	// A node considered again in the same Tick decides again, replacing the earlier decision
	PendingPrimedInstances.RemoveAllSwap([&NodeDesc](const FPendingPrimedInstance& Pending) { return Pending.NodeDesc == &NodeDesc; }, EAllowShrinking::No);

	FUAFAnimNodePrimedInstanceDataArray PrimedInstanceData;
	if (!AnimNodePrimeInstance::PrimeInstance(Context, NodeDesc, PrimedInstanceData, bOutSupported))
	{
		return false;
	}

	if (!PrimedInstanceData.IsEmpty())
	{
		FPendingPrimedInstance& Pending = PendingPrimedInstances.AddDefaulted_GetRef();
		Pending.NodeDesc = &NodeDesc;
		Pending.PrimeInstanceNode = MakeAnimNode<FUAFPrimeInstanceNode>(Context, MoveTemp(PrimedInstanceData));
	}
	return true;
}

	
void FUAFStateTreeNode::BlendTo(FUAFAnimGraphUpdateContext& Context, TConstStructView<FUAFGraphFactoryAsset> AssetData, FUAFTransitionDesc* TransitionBlend)
{
	FUAFAnimNodePtr TargetInstance = FUAFGraphFactoryAssetAnimNodeFactory::CreateUAFAnimNodeFromObject(AssetData, Context);
	TransitionTo(Context, TargetInstance,  TransitionBlend);
}

#if UAF_TRACE_ENABLED
FString FUAFStateTreeNode::GetDebugName() const
{
	if (StateTree)
	{
		return StateTree->GetName();
	}
	else
	{
		return "State Tree";
	}
}

UStruct* FUAFStateTreeNode::GetDebugStruct() const
{
	return FUAFStateTreeNodeDesc::StaticStruct();
}
#endif

FUAFAnimNodePtr  FUAFStateTreeNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
{
	if (StateTree && StateTree->StateTree)
	{
		return MakeAnimNode<FUAFStateTreeNode>(Context, StateTree, &Parameters);
	}

	// The node has no state tree, and thus it can play nothing.
	UE_LOGFMT(LogAnimation, Error,
		"FUAFStateTreeNodeDesc: no state tree asset is set, so the node gives an empty pose. Host: '{Host}'",
		("Host", GetNameSafe(Context.GetHostObject())));

	return MakeAnimNode<FUAFNullPoseNode>(Context);
}

void* FUAFStateTreeNodeDesc::GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack)
{
	if (Id == IUAFAnimNodeDescHasAsset::InterfaceId)
	{
		return static_cast<IUAFAnimNodeDescHasAsset*>(this);
	}

	if (Id == IAnimNodeDescHasParameterBindings::InterfaceId)
	{
		return static_cast<IAnimNodeDescHasParameterBindings*>(this);
	}

	return nullptr;
}

#if WITH_EDITOR
const UUAFRigVMAsset* FUAFStateTreeNodeDesc::GetParameterBindingsAsset() const
{
	return StateTree;
}

bool FUAFStateTreeNodeDesc::RefreshParameterBindings(TArray<FName>* OutDroppedBindings)
{
	return Parameters.Refresh(StateTree, OutDroppedBindings);
}
#endif

}