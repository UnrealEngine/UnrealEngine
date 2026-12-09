// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Math/Vector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNode.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimNodes/Montage/UAFMontageDeadBlendTransitionNode.h"
#include "UAF/AnimNodes/Montage/UAFMontageInertialTransitionNode.h"
#include "UAF/AnimNodes/UAFTimedTransitionNode.h"
#include "UAF/AnimOpCore/UAFAnimOp.h"
#include "UAF/AnimOpCore/UAFAnimOpValueEvaluator.h"
#include "UAF/Attributes/EngineAttributes.h"

#include "UAFMontageSlotInertializationTestTypes.generated.h"

namespace UE::UAF
{
	// (1 in, 1 out) op that records the translation of the first bone of the pose below it, leaving the pose untouched.
	USTRUCT()
	struct FUAFTestMontageSlotProbeAnimOp : public FUAFAnimOp
	{
		GENERATED_BODY()
		UAF_DECLARE_ANIMOP(FUAFTestMontageSlotProbeAnimOp)

		FUAFTestMontageSlotProbeAnimOp()
			: FUAFAnimOp(1, 1)
		{
			InitializeAs<FUAFTestMontageSlotProbeAnimOp>();
		}

		virtual void EvaluateValues(FUAFAnimOpValueEvaluator& Evaluator) override
		{
			const FPoseValueBundleCoWRef* Top = Evaluator.GetEvaluationStack().Peek();
			const TBoundValueMap<FBoneTransformAnimationAttribute>* BoneTransforms = Top ? Top->Get().FindBoneTransforms() : nullptr;
			if (BoneTransforms != nullptr && BoneTransforms->Num() > 0)
			{
				RecordedTranslations.Add(BoneTransforms->GetValue(FAttributeSetIndex(0)).Value.GetTranslation());
			}
		}

		inline static TArray<FVector> RecordedTranslations;
	};

	struct FUAFTestMontageSlotProbeNode;

	// Which inertialization transition a slot blends through in an update.
	enum class ETestInertializationTransition : uint8
	{
		None,
		Inertial,
		DeadBlend,
	};

	// Desc for the probe below, wrap a montage slot desc in it
	USTRUCT()
	struct FUAFTestMontageSlotProbeNodeDesc : public FUAFModifierAnimNodeDesc
	{
		GENERATED_BODY()

		virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	};

	// What the probe saw below the slot in one update.
	struct FTestInertializationRecord
	{
		ETestInertializationTransition Transition = ETestInertializationTransition::None;

		// Time left in the inertialization transition in seconds, or -1 without one.
		float TimeRemaining = -1.0f;

		// Set on the update a new inertialization transition replaced the last one or the montage tree.
		bool bNewTransition = false;
	};

	// Sits directly above a montage slot and records, per update, which inertialization transition the slot blends through and the output pose of the slot.
	// The recordings are statics, since the system that owns the probe is only reachable from the test through its component.
	// The system writes them on a worker thread, but World->Tick blocks until the tick groups it runs in have completed.
	// The test only reads and resets them between ticks, so they need no lock.
	struct FUAFTestMontageSlotProbeNode : FUAFModifierAnimNode
	{
		FUAFTestMontageSlotProbeNode(FUAFAnimGraphUpdateContext& Context, const FUAFTestMontageSlotProbeNodeDesc& InData)
			: FUAFModifierAnimNode(Context)
		{
			InitializeAs<FUAFTestMontageSlotProbeNode>(Context);
			InitializeModifier(Context, InData);
			ProbeOp.SetDebugOwner(this);
			SetPostAnimOp(&ProbeOp);
		}

		// The slot rebuilds its tree in its PreUpdate, so by now its child is final for this update
		virtual void PostUpdate(FUAFAnimGraphUpdateContext& Context) override
		{
			const FUAFAnimNodePtr& SlotNode = GetChild();
			const FUAFAnimNodePtr SlotChild = (SlotNode && SlotNode->HasChildren()) ? SlotNode->GetFirstChild() : FUAFAnimNodePtr();
			FTestInertializationRecord Record;
			const FUAFTimedTransitionNode* TimedTransition = nullptr;
			if (const FUAFMontageInertialTransitionNode* InertialTransition = Cast<FUAFMontageInertialTransitionNode>(SlotChild))
			{
				Record.Transition = ETestInertializationTransition::Inertial;
				TimedTransition = InertialTransition;
			}
			else if (const FUAFMontageDeadBlendTransitionNode* DeadBlendTransition = Cast<FUAFMontageDeadBlendTransitionNode>(SlotChild))
			{
				Record.Transition = ETestInertializationTransition::DeadBlend;
				TimedTransition = DeadBlendTransition;
			}

			if (TimedTransition != nullptr)
			{
				Record.TimeRemaining = TimedTransition->GetTimeRemaining();
				Record.bNewTransition = TimedTransition != LastTransition;
			}
			LastTransition = TimedTransition;

			RecordedInertializationTransitions.Add(Record.Transition);
			RecordedInertializations.Add(Record);
		}

		static void ResetRecordings()
		{
			RecordedInertializationTransitions.Reset();
			RecordedInertializations.Reset();
			FUAFTestMontageSlotProbeAnimOp::RecordedTranslations.Reset();
		}

		inline static TArray<ETestInertializationTransition> RecordedInertializationTransitions;
		inline static TArray<FTestInertializationRecord> RecordedInertializations;

	private:
		FUAFTestMontageSlotProbeAnimOp ProbeOp;

		// Only compared against, to spot a new transition, never dereferenced.
		const FUAFTimedTransitionNode* LastTransition = nullptr;
	};

	inline FUAFAnimNodePtr FUAFTestMontageSlotProbeNodeDesc::CreateInstance(FUAFAnimGraphUpdateContext& Context) const
	{
		return MakeAnimNode<FUAFTestMontageSlotProbeNode>(Context, *this);
	}
}
