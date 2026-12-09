// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimNodes/UAFLayerStackAnimNode.h"

#include "UAFLayeringUtils.h"
#include "UAFLayerStack.h"
#include "AnimNodes/UAFLayerAnimNode.h"
#include "Logging/StructuredLog.h"
#include "Misc/ScopeExit.h"
#include "RewindDebugger/UAFTrace.h"
#include "UAF/AnimNodeCore/UAFAssetTraceInfo.h"
#include "UAF/AnimNodes/UAFNullPoseNode.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"

namespace UE::UAF::Layering
{
	FUAFLayerHostNode::FUAFLayerHostNode(FUAFAnimGraphUpdateContext& Context, const FUAFLayerConfig& InLayerConfig)
		: FUAFAnimNode(Context)
	{
		InitializeAs<FUAFLayerHostNode>(Context);

		BuildLayerChildren(Context, InLayerConfig);

		if (!HasChildren())
		{
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}
	}

#if UAF_TRACE_ENABLED
	FString FUAFLayerHostNode::GetDebugName() const
	{
		return TEXT("Layer Host");
	}

	UStruct* FUAFLayerHostNode::GetDebugStruct() const
	{
		return FUAFLayerHostDesc::StaticStruct();
	}
#endif

	void FUAFLayerHostNode::BuildLayerChildren(FUAFAnimGraphUpdateContext& Context, const FUAFLayerConfig& InLayerConfig)
	{
		if (!InLayerConfig.BaseNodeDesc.IsValid())
		{
			return;
		}

		HostedLayerConfig = &InLayerConfig;

		// Create base layer
		if (const FUAFAnimNodePtr BaseChild = InLayerConfig.BaseNodeDesc.Get()->CreateInstance(Context))
		{
			AddChild(BaseChild);
		}

		// Create all other layers
		// Anim nodes will only be instantiated if they are active here
		// Otherwise tracking their lifetime at runtime via the LayerStateTracker will instantiate them when needed
		LayerStateTracker.Reserve(InLayerConfig.LayerNodeDescs.Num());
		for (const TInstancedStruct<FUAFDefaultLayerNodeDesc>& LayerNodeDesc : InLayerConfig.LayerNodeDescs)
		{
			if (LayerNodeDesc.IsValid())
			{
				const bool bActiveLayer = LayerNodeDesc->LayerProperties.LayerEnabled.GetValue(Context.GetVariablesOwner());
				const int32 ChildIndex = AddChild(nullptr);
				if (bActiveLayer)
				{
					// No reason to create the layer node if we disable and blend it out immediately at runtime
					// If we decide to not re-allocate nodes at runtime based on their active state we will have to change this
					FUAFAnimNodePtr LayerBlendChild = LayerNodeDesc->CreateInstance(Context);
					SetChildAt(ChildIndex, LayerBlendChild);
				}

				FUAFLayerSlot& Slot = LayerStateTracker.AddDefaulted_GetRef();
				Slot.bActive = bActiveLayer;
				Slot.ChildIndex = ChildIndex;
			}
		}

		ensure(LayerStateTracker.Num() == InLayerConfig.LayerNodeDescs.Num());
	}

	void FUAFLayerHostNode::ResetLayers()
	{
		ResetChildren();
		LayerStateTracker.Reset();
		HostedLayerConfig = nullptr;
	}

	void FUAFLayerHostNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFAnimNode::PreUpdate(Context);

		if (HostedLayerConfig == nullptr)
		{
			return;
		}

		FUAFAssetInstance* VariablesOwner = Context.GetVariablesOwner();
		for (int32 SlotIndex = 0; SlotIndex < LayerStateTracker.Num(); ++SlotIndex)
		{
			FUAFLayerSlot& Slot = LayerStateTracker[SlotIndex];
			if (Slot.ChildIndex == INDEX_NONE)
			{
				continue;
			}

			if (Slot.bActive)
			{
				if (IUAFLayerNode* LayerNode = Cast<IUAFLayerNode>(GetChildAt(Slot.ChildIndex)))
				{
					if (LayerNode->CanBePruned())
					{
						// Prune no longer active branches
						SetChildAt(Slot.ChildIndex, nullptr);
						Slot.bActive = false;
					}
				}
			}
			else
			{
				// Check if inactive layers need to be reactivated
				// Blend-in behavior is handled by the layer in Post Update
				if (ensureMsgf(HostedLayerConfig->LayerNodeDescs.IsValidIndex(SlotIndex), TEXT("There is a mismatch between the slot tracker and the layer config - this should never happen")))
				{
					if (const bool bShouldBeActive = HostedLayerConfig->LayerNodeDescs[SlotIndex]->LayerProperties.LayerEnabled.GetValue(VariablesOwner))
					{
						FUAFAnimNodePtr LayerChild = HostedLayerConfig->LayerNodeDescs[SlotIndex]->CreateInstance(Context);
						SetChildAt(Slot.ChildIndex, LayerChild);
						Slot.bActive = true;

						if (IUAFLayerNode* LayerNode = Cast<IUAFLayerNode>(LayerChild))
						{
							LayerNode->ResetBlendState();
						}
					}
				}
			}
		}
	}

#if DO_CHECK
	uint32 FUAFLayerHostNode::ValidateAnimOps(uint32 NumAnimOpInputs)
	{
		const bool bHasBase = GetNumChildren() > 0 && GetChildAt(0).IsValid();

		if (!bHasBase)
		{
			// No base: layer stack acts as a leaf with a (0 in, 1 out) with a FUAFNullAnimOp
			// Can reuse the base validation in this case
			return FUAFAnimNode::ValidateAnimOps(NumAnimOpInputs);
		}

		// If a base exists, no matter the amount of layers, the layer stack node should output exactly one output [Base (0 in, 1 out), Each Layer (2 in, 1 out)]
		// In this case, the layer stack itself does not produce a animOp at all, so we have to implement our own validation instead of relying on base
		// A stack modifier chain is a single child that also outputs exactly one output.
		ensureMsgf(GetPreAnimOp() == nullptr, TEXT("A layer stack node does not use a PreAnimOp."));
		ensureMsgf(GetPostAnimOp() == nullptr, TEXT("A layer stack node with a Base layer must not declare a PostAnimOp; the layer chain produces the final output."));

		return NumAnimOpInputs;
	}
#endif

	FUAFAnimNodePtr FUAFLayerHostDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		if (const FLayerStackBuildScope* BuildScope = Context.FindScoped<FLayerStackBuildScope>())
		{
			if (BuildScope->LayerConfig != nullptr)
			{
				return MakeAnimNode<FUAFLayerHostNode>(Context, *BuildScope->LayerConfig);
			}
		}

		ensureMsgf(false, TEXT("FUAFLayerHostDesc was instantiated outside of a layer stack with stack modifiers."));
		return MakeAnimNode<FUAFNullPoseNode>(Context);
	}

	void FUAFLayerConfig::BuildStackModifiers(const TArray<TInstancedStruct<FUAFModifierAnimNodeDesc>>& InModifiers)
	{
		const bool bHasValidModifier = InModifiers.ContainsByPredicate([](const TInstancedStruct<FUAFModifierAnimNodeDesc>& Modifier)
		{
			return Modifier.IsValid();
		});

		if (!bHasValidModifier)
		{
			StackModifierChain = FUAFAnimNodeDescEx();
			return;
		}

		const TInstancedStruct<FUAFAnimNodeDesc> LayerHostDesc = TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFLayerHostDesc>();
		StackModifierChain.Build(LayerHostDesc, InModifiers);
	}

	FUAFAnimNodePtr FUAFLayerStackNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		if (!LayerStack)
		{
			UE_LOGF(LogAnimation, Error, "Tried to create a layer stack anim node instance without a valid layer stack reference.");
			return MakeAnimNode<FUAFNullPoseNode>(Context);
		}

		if (!LayerStack->AnimNodeLayerConfig.BaseNodeDesc.IsValid())
		{
			UE_LOGFMT(LogAnimation, Error,
				"Layer stack [{LayerStack}] doesn't have valid AnimNode data. Check the asset to see if the used layer content is supported and Generation Mode is set to create AnimNode data.",
				GetNameSafe(LayerStack));
			return MakeAnimNode<FUAFNullPoseNode>(Context);
		}
		
		return MakeAnimNode<FUAFLayerStackNode>(Context, *this);
	}

	void* FUAFLayerStackNodeDesc::GetInterface(FUAFAnimNodeDescInterfaceId Id, FUAFAnimNodeDescVisitorStack& VisitorStack)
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
	const UUAFRigVMAsset* FUAFLayerStackNodeDesc::GetParameterBindingsAsset() const
	{
		return LayerStack;
	}

	bool FUAFLayerStackNodeDesc::RefreshParameterBindings(TArray<FName>* OutDroppedBindings)
	{
		return Parameters.Refresh(LayerStack, OutDroppedBindings);
	}
#endif

	UObject* FUAFLayerStackNodeDesc::GetAsset() const
	{
		return LayerStack;
	}

	FName FUAFLayerStackNodeDesc::GetAssetPropertyName() const
	{
		return GET_MEMBER_NAME_CHECKED(FUAFLayerStackNodeDesc, LayerStack);
	}

	FUAFLayerStackNode::FUAFLayerStackNode(FUAFAnimGraphUpdateContext& Context, const FUAFLayerStackNodeDesc& InLayers)
		: FUAFLayerHostNode(Context)
		, NodeDesc(InLayers)
		, AssetInstance(InLayers.LayerStack, Context.GetVariablesOwner())
	{
		InitializeAs<FUAFLayerStackNode>(Context);

		Initialize(Context);
	}
	void FUAFLayerStackNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFLayerStackNode* That = static_cast<FUAFLayerStackNode*>(This);
		Collector.AddPropertyReferencesWithStructARO(FUAFAssetInstance::StaticStruct(), &That->AssetInstance);
	}

	void FUAFLayerStackNode::Reinitialize(FUAFAnimGraphUpdateContext& Context)
	{
		ResetLayers();
		BuildScope.LayerConfig = nullptr;
		SetPostAnimOp(nullptr);
		// The recompiled asset's variable bags have a new layout, so the instance is rebuilt too
		AssetInstance.InitializeFromAsset(NodeDesc.LayerStack, Context.GetVariablesOwner());

		Initialize(Context);
	}

	void FUAFLayerStackNode::Initialize(FUAFAnimGraphUpdateContext& Context)
	{
		// The layers can reference this layer stack, and building it inside itself would recurse without end.
		// Checked before our own instance becomes the variables owner, so that the check does not find it.
		const bool bCanUseLayerStack = Context.CanUseAsset(NodeDesc.LayerStack);

		// The layers read their parameters while they build, so they apply first.
		ParameterSource.Initialize(Context, &NodeDesc.Parameters, AssetInstance);

		// Construct the layers inside our variable scope
		Context.PushVariablesOwner(&AssetInstance);
		ON_SCOPE_EXIT
		{
			Context.PopVariablesOwner();
		};

		// An Asset Parameter Override above this node must not override the layers too.
		TUAFScopedTypeGuard<FAssetParameterOverrideScope> BarrierGuard(Context, ParameterSource.GetBarrier());
		const FUAFLayerConfig& LayerConfig = NodeDesc.LayerStack->AnimNodeLayerConfig;
		LayerStackScope.BuildLayerNames(LayerConfig);

		if (LayerConfig.BaseNodeDesc.IsValid() && bCanUseLayerStack)
		{
			if (LayerConfig.HasStackModifiers())
			{
				// The leaf of the chain builds a FUAFLayerHostNode, which holds the base and the layers.
				// The modifiers and the layers see the same scopes here as during the update.
				BuildScope.LayerConfig = &LayerConfig;
				TUAFScopedTypeGuard<FUAFLayerStackScope> LayerStackScopeGuard(Context, &LayerStackScope);
				TUAFScopedTypeGuard<FLayerStackBuildScope> BuildScopeGuard(Context, &BuildScope);

				if (const FUAFAnimNodePtr ModifierChainRoot = LayerConfig.StackModifierChain.Get()->CreateInstance(Context))
				{
					AddChild(ModifierChainRoot);
				}
			}
			else
			{
				BuildLayerChildren(Context, LayerConfig);
			}
		}

		if (!HasChildren())
		{
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}
		
#if WITH_EDITOR
		CompileCounter = NodeDesc.LayerStack->GetCompileCounter();
#endif
	}

	void FUAFLayerStackNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
#if WITH_EDITOR
		if (NodeDesc.LayerStack->GetCompileCounter() != CompileCounter)
		{
			// Asset Data has changed, reinitialize
			Reinitialize(Context);
		}
		else
#endif
		{
			// Bound parameters track their sources every update, and constants were applied once on creation.
			// Sources resolve against the enclosing variables owner, so this runs before this node pushes its own asset instance.
			ParameterSource.Update(Context, AssetInstance);
		}

		Context.PushScoped(&LayerStackScope);

		// Trace the asset on the node, and an AssetInfo line to show up in the AssetInfo tracks
		UAF_TRACE_ANIM_VALUE(Context.GetDebugContext(), GetDebugInstanceId(), "Asset", FConstStructView::Make(FUAFAssetTraceInfo(NodeDesc.LayerStack)));
		UAF_TRACE_ASSETINFO(Context, GetDebugInstanceId(), NodeDesc.LayerStack, Context.GetTotalWeight(), "Asset");
		
		Context.PushVariablesOwner(&AssetInstance);
		Context.PushScoped(ParameterSource.GetBarrier());

		// A stack modifier can rebuild its input during the update, for example a Modifier Tree whose tree changes.
		// That input is the leaf of the chain, and it needs the config to build the layers again.
		if (BuildScope.LayerConfig != nullptr)
		{
			Context.PushScoped(&BuildScope);
		}

		TRACE_UAF_VARIABLES(&AssetInstance, Context.GetHostObject());

		// Updates the layers inside the scopes above, when the stack has no stack modifiers.
		FUAFLayerHostNode::PreUpdate(Context);
	}

	void FUAFLayerStackNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		// The build scope was pushed last, so it pops first.
		if (BuildScope.LayerConfig != nullptr)
		{
			Context.PopScoped(&BuildScope);
		}

		// The barrier was pushed after the layer stack scope, and scoped types pop in the reverse order of the pushes.
		Context.PopScoped(ParameterSource.GetBarrier());
		Context.PopScoped(&LayerStackScope);

		FUAFAnimNode::PostUpdate(Context);

		Context.PopVariablesOwner();
	}

#if UAF_TRACE_ENABLED
	FString FUAFLayerStackNode::GetDebugName() const
	{
		return TEXT("Layer Stack");
	}

	UStruct* FUAFLayerStackNode::GetDebugStruct() const
	{
		return FUAFLayerStackNodeDesc::StaticStruct();
	}
#endif
	
}
