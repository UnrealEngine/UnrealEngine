// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UAF/AnimNodes/UAFInertialBlendTransitionNode.h"
#include "UAF/AnimNodes/Montage/UAFAnimNodeMontageTypes.h"
#include "UAF/ValueRuntime/PoseValueBundleSnapshot.h"

#define UE_API UAFANIMNODE_API

namespace UE::UAF
{
	// The transition a montage slot uses to smooth its own output across the discontinuity of a montage inertializing in or out.
	// The source is the slot output recorded before the montages changed.
	// The target is the rebuilt montage tree.
	class FUAFMontageInertialTransitionNode : public FUAFInertialBlendTransitionNode, public IUAFMontageTransitionNode, public IUAFMontageInertializationTransitionNode
	{
	public:
		static constexpr FUAFAnimNodeInterfaceId InterfaceId = FUAFAnimNodeInterfaceId::MakeFromString(TEXT("FUAFMontageInertialTransitionNode"));

		// InPrevSource is the slot output recorded the update before InSource, used to measure the source velocity.
		// InPoseDeltaTime is the interval between the two recorded slot outputs.
		UE_API FUAFMontageInertialTransitionNode(
			FUAFAnimGraphUpdateContext& Context,
			FUAFAnimNodePtr InSource,
			FUAFAnimNodePtr InTarget,
			const FPoseValueBundleSnapshot& InPrevSource,
			float InDuration,
			float InPoseDeltaTime);

		// FUAFAnimNode impl
		UE_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;
		UE_API virtual void* GetInterface(FUAFAnimNodeInterfaceId Id, FUAFAnimNodeVisitorStack& VisitorStack) override;
		UE_API virtual float GetChildBlendWeight(int32 ChildIndex) const override;

		// IUAFMontageTransitionNode impl
		virtual bool IsAdditive() const override { return false; }

		// Not supported, the source is the recorded slot output our ops load. The slot never walks into this transition to replace it.
		UE_API virtual FUAFAnimNodePtr SetSourceNode(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePtr NewSource) override;
		UE_API virtual EUAFMontageTransitionState GetMontageTransitionState() const override;
		virtual IUAFTransitionNode* AsTransition() override { return static_cast<IUAFTransitionNode*>(this); }

		// IUAFMontageInertializationTransitionNode impl
		virtual const FUAFAnimNodePtr& GetMontageTree() const override { return GetTarget(); }
		UE_API virtual void SetMontageTree(const FUAFAnimNodePtr& NewMontageTree) override;

#if UAF_TRACE_ENABLED
		UE_API virtual FString GetDebugName() const override;
		UE_API virtual UStruct* GetDebugStruct() const override;
#endif
	};
}

#undef UE_API
