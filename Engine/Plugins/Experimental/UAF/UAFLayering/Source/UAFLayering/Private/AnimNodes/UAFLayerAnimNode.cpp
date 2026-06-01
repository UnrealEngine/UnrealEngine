// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNodes/UAFLayerAnimNode.h"

#include "UAFLayeringUtils.h"
#include "UAFLayerStack.h"
#include "Logging/StructuredLog.h"
#include "UAF/AnimNodes/UAFNullPoseNode.h"
#include "UAF/AnimOps/UAFBlendTwoAnimOp.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"

namespace UE::UAF::Layering
{
	FUAFAnimNodePtr FUAFDefaultLayerNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		switch (BlendMode)
		{
		case EUAFLayerBlendMode::Blend:
			return (LayerProperties.BlendMask.HasBinding() || LayerProperties.BlendMask.GetConstantValue())
				? MakeAnimNode<FUAFBlendPerValueLayerNode>(Context, *this)
				: MakeAnimNode<FUAFBlendLayerNode>(Context, *this);
		case EUAFLayerBlendMode::Additive:
			return MakeAnimNode<FUAFAdditiveLayerNode>(Context, *this);
		case EUAFLayerBlendMode::CacheOnly:
			{
				if (Content.IsValid())
				{
					return Content.Get()->CreateInstance(Context);
				}
				ensureMsgf(false, TEXT("Failed to create CacheOnly layer - invalid content node desc provided"));
				return MakeAnimNode<FUAFNullPoseNode>(Context);
			}
		case EUAFLayerBlendMode::MAX:
		default:
			ensureMsgf(false, TEXT("Failed to create a valid layer blend node - unknown blend mode provided"));
			return MakeAnimNode<FUAFNullPoseNode>(Context);
		}
	}
	
	FUAFLayerNode::FUAFLayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerDesc)
		: FUAFModifierAnimNode(Context)
		, LayerDesc(InLayerDesc)
	{
		InitializeAs<FUAFLayerNode>(Context);
		InitializeModifier(Context, InLayerDesc.Content.Get());
	}

	void FUAFLayerNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFModifierAnimNode::PreUpdate(Context);
		
		// Update child node based on blend state
		if (HasChild())
		{
			if (!LayerBlendInstanceData.bLayerEnabled && !LayerBlendInstanceData.AlphaBlend.IsComplete() && !GetChild()->IsBlendingOut())
			{
				GetChild()->SetIsBlendingOut(true);
			}
			else if (LayerBlendInstanceData.AlphaBlend.IsComplete() && GetChild()->IsBlendingOut())
			{
				GetChild()->SetIsBlendingOut(false);
			}
		}
	}

	void FUAFLayerNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFModifierAnimNode::PostUpdate(Context);
		
		// Evaluate bindings and update instance data 
		FUAFLayeringUtils::UpdateLayerBlendData(LayerBlendInstanceData, LayerDesc.LayerProperties, Context.GetVariablesOwner());
		
		// Update the layer blend after instance data has been updated based on bindings 
		LayerBlendInstanceData.AlphaBlend.Update(Context.GetDeltaTime());
		
		// Update the cached effective layer weight post blend update 
		LayerBlendInstanceData.EffectiveLayerWeight = LayerBlendInstanceData.AlphaBlend.GetBlendedValue();
	}

	void* FUAFLayerNode::GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack)
	{
		if (Id == IUAFLayerNode::InterfaceId)
		{
			return static_cast<IUAFLayerNode*>(this);
		}
		
		return FUAFModifierAnimNode::GetInterface(Id, VisitorStack);
	}

	void FUAFLayerNode::ResetBlendState()
	{
		LayerBlendInstanceData.bLayerEnabled = false;
		LayerBlendInstanceData.EffectiveLayerWeight = 0.0f;
		LayerBlendInstanceData.AlphaBlend.Reset();
	}

	bool FUAFLayerNode::IsFullyBlendedOut() const
	{
		return !LayerBlendInstanceData.bLayerEnabled && LayerBlendInstanceData.AlphaBlend.IsComplete();
	}

#if DO_CHECK
	uint32 FUAFLayerNode::ValidateAnimOps(uint32 NumAnimOpInputs)
	{
		// Every layer wraps a single content child and uses a (2 in, 1 out) PostAnimOp (BlendTwo / BlendTwoPerValue / ApplyAdditive) 
		// to combine that child's output with the previous layer's output left on the evaluation stack.
		if (HasChild())
		{
			const FUAFAnimOp* PostOp = GetPostAnimOp();
			ensureMsgf(PostOp && PostOp->GetNumInputs() == 2 && PostOp->GetNumOutputs() == 1, TEXT("Layer nodes must declare a (2 in, 1 out) PostAnimOp"));
		}
		return FUAFAnimNode::ValidateAnimOps(NumAnimOpInputs);
	}
#endif

#if UAF_TRACE_ENABLED
	FString FUAFLayerNode::GetDebugName() const
	{
		return LayerDesc.LayerName.ToString();
	}

	UStruct* FUAFLayerNode::GetDebugStruct() const
	{
		return FUAFDefaultLayerNodeDesc::StaticStruct();
	}
#endif

	FUAFBlendLayerNode::FUAFBlendLayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerDesc)
		: FUAFLayerNode(Context, InLayerDesc)
	{
		InitializeAs<FUAFBlendLayerNode>(Context);

		// If the layer content node was created successfully, add our animOp
		if (HasChild())
		{
			SetPostAnimOp(&BlendOp);
		}
	}
	
	void FUAFBlendLayerNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFLayerNode::PostUpdate(Context);
		
		// BlendOp properties are updated in PostUpdate instead of PreUpdate because there is an expectation that a layers content child
		// can modify the layers blend data and have it affect the outcome within the same frame (e.g. set layer weight)
		BlendOp.SetInterpolationAlpha(LayerBlendInstanceData.EffectiveLayerWeight);
	}

	void FUAFBlendLayerNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFBlendLayerNode* That = static_cast<FUAFBlendLayerNode*>(This);
		Collector.AddPropertyReferencesWithStructARO(FUAFBlendTwoAnimOp::StaticStruct(), &That->BlendOp);
	}

	FUAFBlendPerValueLayerNode::FUAFBlendPerValueLayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerDesc)
		: FUAFLayerNode(Context, InLayerDesc)
	{
		InitializeAs<FUAFBlendPerValueLayerNode>(Context);

		// If the layer content node was created successfully, add our animOp
		if (HasChild())
		{
			SetPostAnimOp(&BlendOp);
		}
	}

	void FUAFBlendPerValueLayerNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFLayerNode::PostUpdate(Context);
		
		// BlendOp properties are updated in PostUpdate instead of PreUpdate because there is an expectation that a layers content child
		// can modify the layers blend data and have it affect the outcome within the same frame (e.g. updating the used blend mask)
		UUAFBlendMask* BlendMask = LayerDesc.LayerProperties.BlendMask.GetValue<UUAFBlendMask>(Context.GetVariablesOwner());
		BlendOp.SetLinearWeightB(LayerBlendInstanceData.EffectiveLayerWeight);
		BlendOp.SetBlendMask(BlendMask);
	}

	void FUAFBlendPerValueLayerNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFBlendPerValueLayerNode* That = static_cast<FUAFBlendPerValueLayerNode*>(This);
		Collector.AddPropertyReferencesWithStructARO(FUAFBlendTwoPerValueAnimOp::StaticStruct(), &That->BlendOp);
	}

	FUAFAdditiveLayerNode::FUAFAdditiveLayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerDesc)
		: FUAFLayerNode(Context, InLayerDesc)
	{
		InitializeAs<FUAFAdditiveLayerNode>(Context);
		
		// If the layer content node was created successfully, add our animOp
		if (HasChild())
		{
			SetPostAnimOp(&AdditiveOp);
		}
	}
	
	void FUAFAdditiveLayerNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFLayerNode::PostUpdate(Context);
		
		// BlendOp properties are updated in PostUpdate instead of PreUpdate because there is an expectation that a layers content child
		// can modify the layers blend data and have it affect the outcome within the same frame (e.g. updating the used blend mask)
		UUAFBlendMask* BlendMask = LayerDesc.LayerProperties.BlendMask.GetValue<UUAFBlendMask>(Context.GetVariablesOwner());
		AdditiveOp.SetAdditiveWeight(LayerBlendInstanceData.EffectiveLayerWeight);
		AdditiveOp.SetBlendMask(BlendMask);
	}

	void FUAFAdditiveLayerNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFAdditiveLayerNode* That = static_cast<FUAFAdditiveLayerNode*>(This);
		Collector.AddPropertyReferencesWithStructARO(FUAFApplyAdditiveAnimOp::StaticStruct(), &That->AdditiveOp);
	}
}
