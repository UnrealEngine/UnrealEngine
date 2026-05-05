// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNodes/UAFLayerStackAnimNode.h"

#include "UAFLayeringUtils.h"
#include "UAFLayerStack.h"
#include "AnimNodes/UAFLayerAnimNode.h"
#include "Logging/StructuredLog.h"
#include "UAF/AnimNodes/UAFNullPoseNode.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"

namespace UE::UAF::Layering
{
	FUAFAnimNodePtr FUAFLayerStackAnimNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		if (!LayerStack)
		{
			UE_LOGF(LogAnimation, Error, "Tried to create a layer stack anim node instance without a valid layer stack reference.");
			return MakeAnimNode<FUAFNullPoseNode>(Context);
		}

		if (!LayerStack->GeneratedLayers.BaseNodeDesc.IsValid())
		{
			UE_LOGFMT(LogAnimation, Error,
				"Layer stack [{0}] doesn't have valid AnimNode data. Check the asset to see if the used layer content is supported and Generation Mode is set to create AnimNode data.",
				GetNameSafe(LayerStack));
			return MakeAnimNode<FUAFNullPoseNode>(Context);
		}
		
		// We copy the generated layers into the layer stack anim node to avoid accessing invalid memory e.g. if the layer stack is 
		// recompiled while the anim node is still running 
		return MakeAnimNode<FUAFLayerStackAnimNode>(Context, LayerStack->GeneratedLayers);
	}

	FUAFLayerStackAnimNode::FUAFLayerStackAnimNode(FUAFAnimGraphUpdateContext& Context, const FUAFLayerConfig& InLayers)
		: FUAFAnimNode(Context) 
		, LayerConfig(InLayers)
	{
		InitializeAs<FUAFLayerStackAnimNode>(Context);
		
		if (LayerConfig.BaseNodeDesc.IsValid())
		{
			if (const FUAFAnimNodePtr BaseChild = LayerConfig.BaseNodeDesc->CreateInstance(Context))
			{
				AddChild(BaseChild);
			}
			
			LayerStateTracker.Reserve(LayerConfig.LayerNodeDescs.Num());
			for (const TInstancedStruct<FUAFDefaultLayerNodeDesc>& LayerNodeDesc : LayerConfig.LayerNodeDescs)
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
			
			ensure(LayerStateTracker.Num() == LayerConfig.LayerNodeDescs.Num());
		}
		
		if (!HasChildren())
		{
			SetPostAnimOp(FUAFNullAnimOp::Get());
		}
	}
	
	void FUAFLayerStackAnimNode::PreUpdate(FUAFAnimGraphUpdateContext& GraphContext)
	{
		FUAFAnimNode::PreUpdate(GraphContext);
		
		FUAFAssetInstance* VariablesOwner = GraphContext.GetVariablesOwner();
		for (int32 SlotIndex = 0; SlotIndex < LayerStateTracker.Num(); ++SlotIndex)
		{
			FUAFLayerSlot& Slot = LayerStateTracker[SlotIndex];
			if (Slot.ChildIndex == INDEX_NONE)
			{
				continue;
			}
			
			if (Slot.bActive)
			{
				// Prune no longer active branches 
				if (IUAFLayerNode* LayerNode = Cast<IUAFLayerNode>(GetChildAt(Slot.ChildIndex)))
				{
					if (LayerNode->IsFullyBlendedOut())
					{
						SetChildAt(Slot.ChildIndex, nullptr);
						Slot.bActive = false;
					}
				}
			}
			else
			{
				// Check if inactive layers need to be reactivated 
				// Blend-in behavior is handled by the layer in Post Update
				if (ensureMsgf(LayerConfig.LayerNodeDescs.IsValidIndex(SlotIndex), TEXT("There is a mismatch between the slot tracker and the layer config - this should never happen")))
				{
					if (const bool bShouldBeActive = LayerConfig.LayerNodeDescs[SlotIndex]->LayerProperties.LayerEnabled.GetValue(VariablesOwner))
					{
						FUAFAnimNodePtr LayerChild = LayerConfig.LayerNodeDescs[SlotIndex]->CreateInstance(GraphContext);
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

	void FUAFLayerStackAnimNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFLayerStackAnimNode* That = static_cast<FUAFLayerStackAnimNode*>(This);
		Collector.AddPropertyReferencesWithStructARO(FUAFLayerConfig::StaticStruct(), &That->LayerConfig);
	}

#if UAF_TRACE_ENABLED	
	FString FUAFLayerStackAnimNode::GetDebugName() const
	{
		return TEXT("Layer Stack");
	}

	UStruct* FUAFLayerStackAnimNode::GetDebugStruct() const
	{
		return FUAFLayerStackAnimNodeDesc::StaticStruct();
	}
#endif
	
}
