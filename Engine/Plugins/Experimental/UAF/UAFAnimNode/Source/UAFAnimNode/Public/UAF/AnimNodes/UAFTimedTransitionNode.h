// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AlphaBlend.h"
#include "UAF/AnimNodeCore/UAFAnimNode.h"
#include "UAF/AnimNodeCore/UAFBlendOutModifierNode.h"
#include "UAF/AnimNodeCore/UAFInlineAnimNode.h"
#include "UAF/AnimNodeCore/IUAFTransitionNode.h"
#include "UAF/AnimNodeCore/IUAFTransitionContainerNode.h"
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"

#include "UAFTimedTransitionNode.generated.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	UENUM()
	// Phase Synchronization mode for transitions
	enum class EUAFTimedTransitionPhaseSync : uint8
	{
		// No Synchronization
		None,
		// Target animation will start in sync with source animation, then animations will be kept in sync through the transition
		Continuous,
		// Target animation will start in sync with source animation, then source and target will update independently during the transition 
		OnStart
	};
	
	/**
	 * FUAFTimedTransitionNode
	 */
	class FUAFTimedTransitionNode : public FUAFAnimNode, public IUAFTransitionNode, public IUAFTransitionContainerNode, public IUAFAnimNodeTimeline 
	{
	public:
		// Deliberately no id of its own: a derived transition that does not declare one would inherit it and
		// clone as this type. The source modifier starts blending out, as the context constructor leaves it,
		// because a clone whose source slot is empty has no record to read that back from.
		explicit FUAFTimedTransitionNode(EForceInit)
			: FUAFAnimNode(ForceInit)
			, SourceModifier(ForceInit)
		{
			SetSourceIsBlendingOut(true);
		}

		UE_API FUAFTimedTransitionNode(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr InSource, FUAFAnimNodePtr InTarget, float InDuration, EAlphaBlendOption InBlendOption,
									EUAFTimedTransitionPhaseSync InPhaseSync = EUAFTimedTransitionPhaseSync::None);

		// ITransitionInstance impl

		// Final because SetSource and SetTarget are not virtual. An override would read a different
		// child slot than the setters write, and the pair would desynchronize.
		virtual const FUAFAnimNodePtr& GetSource() const override final;
		virtual const FUAFAnimNodePtr& GetTarget() const override final;
		UE_API virtual FUAFAnimNodePtr ReleaseSource() override;
		UE_API virtual FUAFAnimNodePtr ReleaseTarget() override;
		virtual bool IsComplete() const override;

		// ITransitionContainer impl
		UE_API virtual void NotifyTransitionComplete(const IUAFTransitionNode& TransitionNode) override;
		
		//IUAFAnimNodeTimeline implementation
				
		// Update current state
		UE_API virtual FPhaseValue ComputePhaseVelocity(float DeltaTime) override;
		
		// Get current state
		UE_API virtual void GetTimelineState(FUAFAnimNodeTimelineState& OutTimelineState) const override;
		
		// FUAFAnimNode impl
		UE_API virtual void NetSerialize(FUAFNetArchive& NetAr) override;
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
		UE_API virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override;
		UE_API virtual float GetChildBlendWeight(int32 ChildIndex) const override;

		// The source slot holds our own SourceModifier, which GetSource reads through
		virtual FUAFAnimNode* GetInlineChildAt(int32 ChildIndex) override { return ChildIndex == SourceChildIndex ? SourceModifier.Get() : nullptr; }

		void GetChildTimelines(IUAFAnimNodeTimeline*& TimelineA, IUAFAnimNodeTimeline*& TimelineB);
		UE_API virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override;

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif

	protected:
		// FUAFAnimNode impl
		UE_API virtual void BeginDestroy(FUAFAnimGraphUpdateContext& Context) override;

		static constexpr int32 SourceChildIndex = 0;
		static constexpr int32 TargetChildIndex = 1;

		UE_API float GetSourceWeight() const;
		UE_API float GetTargetWeight() const;

		// Sets the pose we transition away from, an invalid pointer clears it
		UE_API void SetSource(const FUAFAnimNodePtr& NewSource);

		// Sets the pose we transition towards, an invalid pointer clears it
		void SetTarget(const FUAFAnimNodePtr& NewTarget);

		// Sets whether or not the source is blending out, its sub-hierarchy reads the flag from the update context
		// The source of a plain transition always blends out, a montage transition blends its source back in
		void SetSourceIsBlendingOut(bool bIsBlendingOut);

		// Marks the source as blending out. The target blends in, so it needs no modifier.
		// Only attached as a child while it wraps a pose
		TUAFInlineAnimNode<FUAFBlendOutModifierNode> SourceModifier;

		// Duration of the blend in Seconds
		float Duration = 0.25;
		EAlphaBlendOption BlendOption = UE::Anim::DefaultBlendOption;
		EUAFTimedTransitionPhaseSync PhaseSync = EUAFTimedTransitionPhaseSync::None;
		FUAFAnimNodeTimelineState TimelineState;

		float TimeRemaining = 0.0f;
		bool bNestedTransitionComplete = false;
		bool bPushedTargetPhase = false;
	};
	
	//////////////////////////////////////////////////////////////////////////
	// Inline implementation

	inline const FUAFAnimNodePtr& FUAFTimedTransitionNode::GetSource() const
	{
		// The modifier wraps the source, and it holds an empty slot when we have none, so this
		// reports an invalid pointer for a transition without a source
		return SourceModifier->GetChild();
	}

	inline const FUAFAnimNodePtr& FUAFTimedTransitionNode::GetTarget() const
	{
		return GetChildAt(TargetChildIndex);
	}

	inline void FUAFTimedTransitionNode::SetTarget(const FUAFAnimNodePtr& NewTarget)
	{
		SetChildAt(TargetChildIndex, NewTarget);
	}

	inline void FUAFTimedTransitionNode::SetSourceIsBlendingOut(bool bIsBlendingOut)
	{
		SourceModifier->SetIsBlendingOut(bIsBlendingOut);
	}

	inline bool FUAFTimedTransitionNode::IsComplete() const
	{
		return TimeRemaining <= 0.0f;
	}
}

#undef UE_API
