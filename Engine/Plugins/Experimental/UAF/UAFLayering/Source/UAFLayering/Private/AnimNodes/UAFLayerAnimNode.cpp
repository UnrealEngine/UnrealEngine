// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNodes/UAFLayerAnimNode.h"

#include "UAFLayeringUtils.h"
#include "UAFLayerStack.h"
#include "Logging/StructuredLog.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/UAFNullPoseNode.h"
#include "UAF/AnimOps/UAFBlendTwoAnimOp.h"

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
			return MakeAnimNode<FUAFCacheOnlyLayerNode>(Context, *this);
		case EUAFLayerBlendMode::MAX:
		default:
			ensureMsgf(false, TEXT("Failed to create a valid layer blend node - unknown blend mode provided"));
			return MakeAnimNode<FUAFNullPoseNode>(Context);
		}
	}
	
	FUAFLayerNode::FUAFLayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerDesc)
		: FUAFBlendOutModifierNode(Context)
		, LayerDesc(InLayerDesc)
	{
		InitializeAs<FUAFLayerNode>(Context);
		InitializeModifier(Context, InLayerDesc.Content.Get());

		// The child node is fixed from here on, so its content state is looked up once
		ChildContentState = FindInterface<IUAFNodeContentState>(EUAFAnimNodeSearchMode::StopAtNonModifier);
		if (ChildContentState != nullptr)
		{
			// The child node reads the binding itself, so the fade out duration is set once
			ChildContentState->SetParentFadeOutDurationBinding(LayerDesc.LayerProperties.BlendOutTime);
		}
	}

	void FUAFLayerNode::PreUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		// Only the layer knows whether it fades away. Our content reads the flag from the update context,
		// so we resolve it before the base class pushes it.
		//
		// We read the binding instead of LayerBlendInstanceData.bLayerEnabled. PostUpdate refreshes that
		// member, so here it still holds the value from our previous update. ResetBlendState also clears it
		// to arm the blend in, which would mark a layer that just got enabled as blending out.
		const bool bLayerEnabled = LayerDesc.LayerProperties.LayerEnabled.GetValue(Context.GetVariablesOwner());
		const bool bLayerSuspended = LayerBlendInstanceData.bLayerSuspended;
		SetIsBlendingOut((!bLayerEnabled || bLayerSuspended) && !LayerBlendInstanceData.AlphaBlend.IsComplete());

		FUAFBlendOutModifierNode::PreUpdate(Context);

		// Let the child node know that it can release any held content.
		if (ChildContentState != nullptr && !ChildContentState->IsActive() && IsFullyBlendedOut())
		{
			ChildContentState->ReleaseHeldContent();
		}
	}

	void FUAFLayerNode::PostUpdate(FUAFAnimGraphUpdateContext& Context)
	{
		FUAFBlendOutModifierNode::PostUpdate(Context);

		// Content without anything to play suspends the layer
		if (ChildContentState != nullptr)
		{
			LayerBlendInstanceData.bContentRequestsSuspension = !ChildContentState->IsActive();
			LayerBlendInstanceData.ContentBlendTime = ChildContentState->GetChildFadeDurationOverride();
		}

		// Evaluate bindings and update instance data
		FUAFLayeringUtils::UpdateLayerBlendData(LayerBlendInstanceData, LayerDesc.LayerProperties, Context.GetVariablesOwner());

		// Update the layer blend after instance data has been updated based on bindings
		LayerBlendInstanceData.AlphaBlend.Update(Context.GetDeltaTime());

		// Update the cached effective layer weight post blend update
		LayerBlendInstanceData.EffectiveLayerWeight = LayerBlendInstanceData.AlphaBlend.GetBlendedValue();

		LayerBlendInstanceData.bHasUpdated = true;
	}

	void* FUAFLayerNode::GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack)
	{
		if (Id == IUAFLayerNode::InterfaceId)
		{
			return static_cast<IUAFLayerNode*>(this);
		}

		return FUAFBlendOutModifierNode::GetInterface(Id, VisitorStack);
	}

	void FUAFLayerNode::ResetBlendState()
	{
		LayerBlendInstanceData.bLayerEnabled = false;
		LayerBlendInstanceData.bLayerSuspended = false;
		LayerBlendInstanceData.bIsBlendTimedByContent = false;
		LayerBlendInstanceData.bHasUpdated = false;
		LayerBlendInstanceData.EffectiveLayerWeight = 0.0f;

		// Complete at zero. A reset alpha blend runs to one, which a layer suspended by its content from the start
		// never retargets, so it would blend in over empty content.
		LayerBlendInstanceData.AlphaBlend.SetBlendTime(0.0f);
		LayerBlendInstanceData.AlphaBlend.SetValueRange(0.0f, 0.0f);
		LayerBlendInstanceData.AlphaBlend.Update(0.0f);
	}

	bool FUAFLayerNode::CanBePruned() const
	{
		// Whatever suspends the layer lives within it and could never enable it again once pruned
		return IsFullyBlendedOut() && !LayerBlendInstanceData.bLayerSuspended;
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
		// A layer always has a content child, so this checks every layer.
		const FUAFAnimOp* PostOp = GetPostAnimOp();
		ensureMsgf(PostOp && PostOp->GetNumInputs() == 2 && PostOp->GetNumOutputs() == 1, TEXT("Layer nodes must declare a (2 in, 1 out) PostAnimOp"));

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

	FUAFCacheOnlyLayerNode::FUAFCacheOnlyLayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerDesc)
		: FUAFLayerNode(Context, InLayerDesc)
	{
		InitializeAs<FUAFCacheOnlyLayerNode>(Context);
	}

#if DO_CHECK
	uint32 FUAFCacheOnlyLayerNode::ValidateAnimOps(uint32 NumAnimOpInputs)
	{
		// No PostAnimOp, our content caches its pose and leaves the previous layer's output in place
		return FUAFAnimNode::ValidateAnimOps(NumAnimOpInputs);
	}
#endif

	FUAFBlendLayerNode::FUAFBlendLayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFDefaultLayerNodeDesc& InLayerDesc)
		: FUAFLayerNode(Context, InLayerDesc)
	{
		InitializeAs<FUAFBlendLayerNode>(Context);

		SetPostAnimOp(&BlendOp);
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

		SetPostAnimOp(&BlendOp);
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
		
		SetPostAnimOp(&AdditiveOp);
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
