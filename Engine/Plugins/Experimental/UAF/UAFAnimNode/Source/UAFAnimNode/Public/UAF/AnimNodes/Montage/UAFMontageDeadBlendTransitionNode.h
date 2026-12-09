// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AlphaBlend.h"
#include "UAF/AnimNodes/UAFDeadBlendTransitionNode.h"
#include "UAF/AnimNodes/Montage/UAFAnimNodeMontageTypes.h"
#include "UAF/AnimOps/UAFExtrapolateTowardsPoseAnimOp.h"
#include "UAF/ValueRuntime/PoseValueBundleSnapshot.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	/**
	 * The transition a montage slot uses to dead blend its own output when a montage inertializes in or out.
	 * The source is the slot output recorded before the montages changed.
	 * The transition extrapolates the source and cross-fades it into the target, the rebuilt montage tree.
	 */
	class FUAFMontageDeadBlendTransitionNode : public FUAFDeadBlendTransitionNode, public IUAFMontageTransitionNode, public IUAFMontageInertializationTransitionNode
	{
	public:
		static constexpr FUAFAnimNodeInterfaceId InterfaceId = FUAFAnimNodeInterfaceId::MakeFromString(TEXT("FUAFMontageDeadBlendTransitionNode"));

		/**
		 * InCurrSource is the newest recorded slot output, the pose InSource outputs.
		 * InPrevSource is the slot output recorded the update before InCurrSource, used to measure the source velocity.
		 * InPoseDeltaTime is the interval between the two recorded slot outputs.
		 * InBlendOption shapes the cross-fade into the target.
		 * InExtrapolationSettings limit how far and how fast the source is extrapolated.
		 * Without a source, a target and a positive duration the transition gets no history and passes the target through.
		 */
		UE_API FUAFMontageDeadBlendTransitionNode(
			FUAFAnimGraphUpdateContext& Context,
			FUAFAnimNodePtr InSource,
			FUAFAnimNodePtr InTarget,
			const FPoseValueBundleSnapshot& InPrevSource,
			const FPoseValueBundleSnapshot& InCurrSource,
			float InDuration,
			float InPoseDeltaTime,
			EAlphaBlendOption InBlendOption,
			const FUAFExtrapolateTowardsSettings& InExtrapolationSettings);

		// FUAFAnimNode impl
		virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
		virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override;
		virtual float GetChildBlendWeight(int32 ChildIndex) const override;

		// IUAFMontageTransitionNode impl
		virtual bool IsAdditive() const override { return false; }

		// Not supported.
		// The source is the recorded slot output our ops load.
		// The slot never walks into this transition to replace it.
		virtual FUAFAnimNodePtr SetSourceNode(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr NewSource) override;
		virtual EUAFMontageTransitionState GetMontageTransitionState() const override;
		virtual IUAFTransitionNode* AsTransition() override { return static_cast<IUAFTransitionNode*>(this); }

		// IUAFMontageInertializationTransitionNode impl
		virtual const FUAFAnimNodePtr& GetMontageTree() const override { return GetTarget(); }
		virtual void SetMontageTree(const FUAFAnimNodePtr& NewMontageTree) override;

#if UAF_TRACE_ENABLED
		virtual FString GetDebugName() const override;
		virtual UStruct* GetDebugStruct() const override;
#endif
	};
}

#undef UE_API
