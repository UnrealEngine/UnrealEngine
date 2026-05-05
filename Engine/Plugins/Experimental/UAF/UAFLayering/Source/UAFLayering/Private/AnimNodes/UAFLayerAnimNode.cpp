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
				? MakeAnimNode<FUAFBlendPerValueLayerAnimNode>(Context, *this)
				: MakeAnimNode<FUAFBlendLayerAnimNode>(Context, *this);
		case EUAFLayerBlendMode::Additive:
			return MakeAnimNode<FUAFAdditiveLayerAnimNode>(Context, *this);
		case EUAFLayerBlendMode::CacheOnly:
			return MakeAnimNode<FUAFCacheOnlyLayerAnimNode>(Context, *this);
		case EUAFLayerBlendMode::MAX:
		default:
			ensureMsgf(false, TEXT("Failed to create a valid layer blend node - unknown blend mode provided"));
			return MakeAnimNode<FUAFNullPoseNode>(Context);
		}
	}
	
	FUAFLayerAnimNode::FUAFLayerAnimNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerData)
		: FUAFModifierAnimNode(Context)
		, LayerDesc(InLayerData)
	{
		InitializeAs<FUAFLayerAnimNode>(Context);
		InitializeModifier(Context, InLayerData.ContentNodeDesc);
	}

	void FUAFLayerAnimNode::PreUpdate(FUAFAnimGraphUpdateContext& GraphContext)
	{
		FUAFModifierAnimNode::PreUpdate(GraphContext);
		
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

	void FUAFLayerAnimNode::PostUpdate(FUAFAnimGraphUpdateContext& GraphContext)
	{
		FUAFModifierAnimNode::PostUpdate(GraphContext);
		
		// Evaluate bindings and update instance data 
		FUAFLayeringUtils::UpdateLayerBlendData(LayerBlendInstanceData, LayerDesc.LayerProperties, GraphContext.GetVariablesOwner());
		
		// Update the layer blend after instance data has been updated based on bindings 
		LayerBlendInstanceData.AlphaBlend.Update(GraphContext.GetDeltaTime());
		
		// Update the cached effective layer weight post blend update 
		LayerBlendInstanceData.EffectiveLayerWeight = LayerBlendInstanceData.AlphaBlend.GetBlendedValue();
	}

	void* FUAFLayerAnimNode::GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack)
	{
		if (Id == IUAFLayerNode::InterfaceId)
		{
			return static_cast<IUAFLayerNode*>(this);
		}
		
		return FUAFModifierAnimNode::GetInterface(Id, VisitorStack);
	}

	void FUAFLayerAnimNode::ResetBlendState()
	{
		LayerBlendInstanceData.bLayerEnabled = false;
		LayerBlendInstanceData.EffectiveLayerWeight = 0.0f;
		LayerBlendInstanceData.AlphaBlend.Reset();
	}

	bool FUAFLayerAnimNode::IsFullyBlendedOut() const
	{
		return !LayerBlendInstanceData.bLayerEnabled && LayerBlendInstanceData.AlphaBlend.IsComplete();
	}

#if UAF_TRACE_ENABLED
	FString FUAFLayerAnimNode::GetDebugName() const
	{
		return LayerDesc.LayerName.ToString();
	}

	UStruct* FUAFLayerAnimNode::GetDebugStruct() const
	{
		return FUAFDefaultLayerNodeDesc::StaticStruct();
	}
#endif

	FUAFBlendLayerAnimNode::FUAFBlendLayerAnimNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerData)
		: FUAFLayerAnimNode(Context, InLayerData)
	{
		InitializeAs<FUAFBlendLayerAnimNode>(Context);

		// If the layer content node was created successfully, add our animOp
		if (HasChild())
		{
			SetPostAnimOp(&BlendOp);
		}
	}
	
	void FUAFBlendLayerAnimNode::PostUpdate(FUAFAnimGraphUpdateContext& GraphContext)
	{
		FUAFLayerAnimNode::PostUpdate(GraphContext);
		
		// BlendOp properties are updated in PostUpdate instead of PreUpdate because there is an expectation that a layers content child
		// can modify the layers blend data and have it affect the outcome within the same frame (e.g. set layer weight)
		BlendOp.SetInterpolationAlpha(LayerBlendInstanceData.EffectiveLayerWeight);
	}

	void FUAFBlendLayerAnimNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFBlendLayerAnimNode* That = static_cast<FUAFBlendLayerAnimNode*>(This);
		Collector.AddPropertyReferencesWithStructARO(FUAFBlendTwoAnimOp::StaticStruct(), &That->BlendOp);
	}

	FUAFBlendPerValueLayerAnimNode::FUAFBlendPerValueLayerAnimNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerData)
		: FUAFLayerAnimNode(Context, InLayerData)
	{
		InitializeAs<FUAFBlendPerValueLayerAnimNode>(Context);

		// If the layer content node was created successfully, add our animOp
		if (HasChild())
		{
			SetPostAnimOp(&BlendOp);
		}
	}

	void FUAFBlendPerValueLayerAnimNode::PostUpdate(FUAFAnimGraphUpdateContext& GraphContext)
	{
		FUAFLayerAnimNode::PostUpdate(GraphContext);
		
		// BlendOp properties are updated in PostUpdate instead of PreUpdate because there is an expectation that a layers content child
		// can modify the layers blend data and have it affect the outcome within the same frame (e.g. updating the used blend mask)
		UUAFBlendMask* BlendMask = LayerDesc.LayerProperties.BlendMask.GetValue<UUAFBlendMask>(GraphContext.GetVariablesOwner());
		BlendOp.SetLinearWeightB(LayerBlendInstanceData.EffectiveLayerWeight);
		BlendOp.SetBlendMask(BlendMask);
	}

	void FUAFBlendPerValueLayerAnimNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFBlendPerValueLayerAnimNode* That = static_cast<FUAFBlendPerValueLayerAnimNode*>(This);
		Collector.AddPropertyReferencesWithStructARO(FUAFBlendTwoPerValueAnimOp::StaticStruct(), &That->BlendOp);
	}

	FUAFAdditiveLayerAnimNode::FUAFAdditiveLayerAnimNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerData)
		: FUAFLayerAnimNode(Context, InLayerData)
	{
		InitializeAs<FUAFAdditiveLayerAnimNode>(Context);
		
		// If the layer content node was created successfully, add our animOp
		if (HasChild())
		{
			SetPostAnimOp(&AdditiveOp);
		}
	}
	
	void FUAFAdditiveLayerAnimNode::PostUpdate(FUAFAnimGraphUpdateContext& GraphContext)
	{
		FUAFLayerAnimNode::PostUpdate(GraphContext);
		
		// BlendOp properties are updated in PostUpdate instead of PreUpdate because there is an expectation that a layers content child
		// can modify the layers blend data and have it affect the outcome within the same frame (e.g. updating the used blend mask)
		UUAFBlendMask* BlendMask = LayerDesc.LayerProperties.BlendMask.GetValue<UUAFBlendMask>(GraphContext.GetVariablesOwner());
		AdditiveOp.SetAdditiveWeight(LayerBlendInstanceData.EffectiveLayerWeight);
		AdditiveOp.SetBlendMask(BlendMask);
	}

	void FUAFAdditiveLayerAnimNode::AddReferencedObjects(FUAFAnimNode* This, FReferenceCollector& Collector)
	{
		FUAFAdditiveLayerAnimNode* That = static_cast<FUAFAdditiveLayerAnimNode*>(This);
		Collector.AddPropertyReferencesWithStructARO(FUAFApplyAdditiveAnimOp::StaticStruct(), &That->AdditiveOp);
	}

	FUAFCacheOnlyLayerAnimNode::FUAFCacheOnlyLayerAnimNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerData)
		: FUAFLayerAnimNode(Context, InLayerData)
	{
		InitializeAs<FUAFCacheOnlyLayerAnimNode>(Context);

		if (HasChild())
		{
			SetPostAnimOp(&CacheAnimOp);
		}
	}
}
