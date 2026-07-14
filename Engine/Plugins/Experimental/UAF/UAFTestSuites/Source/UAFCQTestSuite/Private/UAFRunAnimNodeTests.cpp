// Copyright Epic Games, Inc. All Rights Reserved.

/*
============================================================================ =
 Run Anim Node verification tests (UAF / AnimNext) - HEADLESS struct tests.

 Generated from the manual QMetry test cases for "UAF - Run Anim Node". These
 "simple verification" tests exercise the editor-time construction and
 configuration of a Run Anim Node's anim-node description (FUAFAnimNodeDescEx)
 at the struct level (headless, no window) and assert each documented Test
 Condition holds.

 The editor-driven, window-visible companion cases (one per AnimNode use-case
 group) live in UAFRunAnimNodeEditorTests.cpp. Neither file drives PIE / runtime
 visual behaviour (strafe warping, additive sync, pose-history artifacts, blend
 playback) - those remain manual.
=============================================================================
*/

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "CQTest.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimNodes/UAFSequencePlayerNode.h"
#include "UAF/AnimNodes/UAFTwoWayBlendNode.h"
#include "UAF/AnimNodes/UAFBlendByBoolNode.h"
#include "UAF/AnimNodes/UAFScalePlayRateNode.h"
#include "UAF/AnimNodes/UAFSimpleTransitionNode.h"
#include "UAF/AnimNodeCore/UAFTransitionDesc.h"
#include "BindableValue/UAFBindableTypes.h"
#include "AnimNode/UAFChooserPlayerNode.h"

using namespace UE::UAF;

// QMetry Test Cases:
//   UE-TC-23774  Two Way Blend
//   UE-TC-23589  Chooser Player
//   UE-TC-23588  Sequence Player
//   UE-TC-23587  Node Operations
//   UE-TC-23569  Scale Play Rate
//   UE-TC-23570  Blend By Bool (editor-construction portion)
TEST_CLASS(FRunAnimNodeTests, "Animation.UAF.Functional")
{
	FUAFAnimNodeDescEx AnimNode;

	AFTER_EACH()
	{
		// Reset the editor-only base / modifier state between cases.
		AnimNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>());
		AnimNode.SetModifiers(TArray<TInstancedStruct<FUAFModifierAnimNodeDesc>>());
	}

	/* 
	-------------------------------------------------------------------------
	  UE-TC-23588  UAF - Run Anim Node - Sequence Player
	  Condition: Sequence Player can be added to Run Anim Node; its asset,
	  Loop Mode and Start Time can be specified.
	-------------------------------------------------------------------------
	*/
	TEST_METHOD(RunAnimNode_SequencePlayer_BaseNode)
	{
		TestCommandBuilder
			.Do(TEXT("Set Sequence Player as the Run Anim Node base node"), [&]()
			{
				FUAFSequencePlayerNodeDesc Desc;
				Desc.LoopMode = EAnimAssetLoopMode::ForceNonLoop;
				Desc.StartTime = 5.0f;  
				AnimNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>(Desc));
			})
			.Then(TEXT("Sequence Player base node is set and configured"), [&]()
			{
				ASSERT_THAT(IsTrue(AnimNode.GetBase().IsValid()));
				ASSERT_THAT(IsTrue(AnimNode.GetBase().GetScriptStruct() == FUAFSequencePlayerNodeDesc::StaticStruct()));

				const FUAFSequencePlayerNodeDesc& Base = AnimNode.GetBase().Get<FUAFSequencePlayerNodeDesc>();
				ASSERT_THAT(AreEqual(EAnimAssetLoopMode::ForceNonLoop, Base.LoopMode));
				ASSERT_THAT(IsNear(5.0f, Base.StartTime, UE_KINDA_SMALL_NUMBER));
			});
	}

	/* 
	-------------------------------------------------------------------------
	  UE-TC-23774  UAF - Run Anim Node - Two Way Blend
	  Condition: Two Way Blend populates two input options plus an Alpha float,
	  an "Update Alpha on Blend" setting and Sync Phase marked true.
	-------------------------------------------------------------------------
	*/
	TEST_METHOD(RunAnimNode_TwoWayBlend_BaseNode)
	{
		TestCommandBuilder
			.Do(TEXT("Set Two Way Blend as the Run Anim Node base node"), [&]()
			{
				FUAFTwoWayBlendDesc Desc;
				Desc.Alpha = FBindableFloat(0.5f);
				Desc.InputA.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());
				Desc.InputB.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());
				AnimNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFTwoWayBlendDesc>(Desc));
			})
			.Then(TEXT("Two Way Blend exposes two inputs, Alpha and sync-phase defaults"), [&]()
			{
				ASSERT_THAT(IsTrue(AnimNode.GetBase().IsValid()));
				ASSERT_THAT(IsTrue(AnimNode.GetBase().GetScriptStruct() == FUAFTwoWayBlendDesc::StaticStruct()));

				const FUAFTwoWayBlendDesc& Base = AnimNode.GetBase().Get<FUAFTwoWayBlendDesc>();

				// Two input options are present (Sequence Player on each).
				ASSERT_THAT(IsTrue(Base.InputA.GetBase().IsValid()));
				ASSERT_THAT(IsTrue(Base.InputB.GetBase().IsValid()));

				// Alpha is a float and carries the value we set.
				ASSERT_THAT(IsNear(0.5f, Base.Alpha.GetConstantValue(), UE_KINDA_SMALL_NUMBER));

				// Defaults documented by the case: sync phase true, update-on-blend-out false.
				ASSERT_THAT(IsTrue(Base.bSyncPhase));
				ASSERT_THAT(IsFalse(Base.bUpdateAlphaOnBlendOut));
			});
	}

	/*
	-------------------------------------------------------------------------
	  UE-TC-23589  UAF - Run Anim Node - Chooser Player
	  Conditions: Chooser Player can be added to Run Anim Node; Evaluation
	  Frequency can be set to On Initial Update / On Loop / On Update.
	-------------------------------------------------------------------------
	*/
	TEST_METHOD(RunAnimNode_ChooserPlayer_BaseNode)
	{
		TestCommandBuilder
			.Do(TEXT("Set Chooser Player as the Run Anim Node base node"), [&]()
			{
				UE::UAF::Chooser::FUAFChooserPlayerNodeDesc Desc;
				Desc.EvaluationFrequency = EChooserEvaluationFrequency::OnInitialUpdate;
				AnimNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<UE::UAF::Chooser::FUAFChooserPlayerNodeDesc>(Desc));
			})
			.Then(TEXT("Chooser Player base node is set with On Initial Update frequency"), [&]()
			{
				ASSERT_THAT(IsTrue(AnimNode.GetBase().IsValid()));
				ASSERT_THAT(IsTrue(AnimNode.GetBase().GetScriptStruct() == UE::UAF::Chooser::FUAFChooserPlayerNodeDesc::StaticStruct()));

				const UE::UAF::Chooser::FUAFChooserPlayerNodeDesc& Base =
					AnimNode.GetBase().Get<UE::UAF::Chooser::FUAFChooserPlayerNodeDesc>();
				ASSERT_THAT(AreEqual(EChooserEvaluationFrequency::OnInitialUpdate, Base.EvaluationFrequency));
			})
			.Then(TEXT("Evaluation Frequency can be changed to On Loop"), [&]()
			{
				AnimNode.GetBase().GetMutable<UE::UAF::Chooser::FUAFChooserPlayerNodeDesc>().EvaluationFrequency = EChooserEvaluationFrequency::OnLoop;
				ASSERT_THAT(AreEqual(EChooserEvaluationFrequency::OnLoop,
					AnimNode.GetBase().Get<UE::UAF::Chooser::FUAFChooserPlayerNodeDesc>().EvaluationFrequency));
			})
			.Then(TEXT("Evaluation Frequency can be changed to On Update"), [&]()
			{
				AnimNode.GetBase().GetMutable<UE::UAF::Chooser::FUAFChooserPlayerNodeDesc>().EvaluationFrequency = EChooserEvaluationFrequency::OnUpdate;
				ASSERT_THAT(AreEqual(EChooserEvaluationFrequency::OnUpdate,
					AnimNode.GetBase().Get<UE::UAF::Chooser::FUAFChooserPlayerNodeDesc>().EvaluationFrequency));
			});
	}

	/* 
	-------------------------------------------------------------------------
	  UE-TC-23570  UAF - Run Anim Node - Blend By Bool (editor-construction part)
	  Conditions: Blend By Bool can be a base node; True/False child nodes can
	  be set; a Simple Transition (Duration 1, Linear) can be configured; a
	  Scale Play Rate modifier can be added.
	  (PIE blend playback is MANUAL-ONLY - see bottom.)
	-------------------------------------------------------------------------
	*/
	TEST_METHOD(RunAnimNode_BlendByBool_BaseNode)
	{
		TestCommandBuilder
			.Do(TEXT("Set Blend By Bool base node with True/False children and a Simple Transition"), [&]()
			{
				FUAFBlendByBoolNodeDesc Desc;
				Desc.BoolValue = FBindableBool(true); // CSV: Blend_Test starts True

				// True node -> walk, False node -> run (both Sequence Players).
				Desc.TrueNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());
				Desc.FalseNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());

				/*
				 CSV: Simple Transition, Duration 1, Blend Option Linear.
				 FUAFSimpleTransitionDesc::CreateInstance is declared without UE_API, so its
				 vtable is not exported from UAFAnimNode. Construct it via the reflection path
				 (InitializeAsScriptStruct) so the owning module builds it - constructing the
				 concrete type directly in this TU would emit the vtable and fail to link.
				*/
				TInstancedStruct<FUAFTransitionDesc> TransitionInstance;
				TransitionInstance.InitializeAsScriptStruct(FUAFSimpleTransitionDesc::StaticStruct());
				FUAFSimpleTransitionDesc& SimpleTransition = TransitionInstance.GetMutable<FUAFSimpleTransitionDesc>();
				SimpleTransition.Duration = 1.0f;
				SimpleTransition.BlendOption = EAlphaBlendOption::Linear;
				Desc.Transition = TransitionInstance;

				AnimNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFBlendByBoolNodeDesc>(Desc));
			})
			.Then(TEXT("Blend By Bool base node is configured with both children and transition"), [&]()
			{
				ASSERT_THAT(IsTrue(AnimNode.GetBase().IsValid()));
				ASSERT_THAT(IsTrue(AnimNode.GetBase().GetScriptStruct() == FUAFBlendByBoolNodeDesc::StaticStruct()));

				const FUAFBlendByBoolNodeDesc& Base = AnimNode.GetBase().Get<FUAFBlendByBoolNodeDesc>();

				ASSERT_THAT(IsTrue(Base.BoolValue.GetConstantValue()));
				ASSERT_THAT(IsTrue(Base.TrueNode.GetBase().IsValid()));
				ASSERT_THAT(IsTrue(Base.FalseNode.GetBase().IsValid()));

				ASSERT_THAT(IsTrue(Base.Transition.IsValid()));
				ASSERT_THAT(IsTrue(Base.Transition.GetScriptStruct() == FUAFSimpleTransitionDesc::StaticStruct()));
				const FUAFSimpleTransitionDesc& TransitionDesc = Base.Transition.Get<FUAFSimpleTransitionDesc>();
				ASSERT_THAT(IsNear(1.0f, TransitionDesc.Duration, UE_KINDA_SMALL_NUMBER));
				ASSERT_THAT(AreEqual(EAlphaBlendOption::Linear, TransitionDesc.BlendOption));
			})
			.Then(TEXT("A Scale Play Rate modifier can be added to the Blend By Bool node"), [&]()
			{
				FUAFScalePlayRateNodeDesc ModifierDesc;
				ModifierDesc.PlayRateMultiplier = FBindableFloat(0.5f);
				AnimNode.AddModifier(TInstancedStruct<FUAFModifierAnimNodeDesc>::Make<FUAFScalePlayRateNodeDesc>(ModifierDesc));

				ASSERT_THAT(AreEqual(1, AnimNode.GetModifiers().Num()));
				ASSERT_THAT(IsTrue(AnimNode.GetModifiers()[0].IsValid()));
				ASSERT_THAT(IsNear(0.5f,
					AnimNode.GetModifiers()[0].Get<FUAFScalePlayRateNodeDesc>().PlayRateMultiplier.GetConstantValue(),
					UE_KINDA_SMALL_NUMBER));
			});
	}

	/*
	-------------------------------------------------------------------------
	  UE-TC-23569  UAF - Run Anim Node - Scale Play Rate
	  Conditions: Scale Play Rate modifier can be added (x0.5, x2) and removed.
	-------------------------------------------------------------------------
	*/
	TEST_METHOD(RunAnimNode_ScalePlayRate_Modifier)
	{
		TestCommandBuilder
			.Do(TEXT("Set a Sequence Player base node"), [&]()
			{
				AnimNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());
			})
			.Then(TEXT("Add Scale Play Rate modifier at x0.5"), [&]()
			{
				FUAFScalePlayRateNodeDesc ModifierDesc;
				ModifierDesc.PlayRateMultiplier = FBindableFloat(0.5f);
				AnimNode.AddModifier(TInstancedStruct<FUAFModifierAnimNodeDesc>::Make<FUAFScalePlayRateNodeDesc>(ModifierDesc));

				ASSERT_THAT(AreEqual(1, AnimNode.GetModifiers().Num()));
				ASSERT_THAT(IsNear(0.5f,
					AnimNode.GetModifiers()[0].Get<FUAFScalePlayRateNodeDesc>().PlayRateMultiplier.GetConstantValue(),
					UE_KINDA_SMALL_NUMBER));
			})
			.Then(TEXT("Change Scale Play Rate to x2"), [&]()
			{
				AnimNode.GetModifiers()[0].GetMutable<FUAFScalePlayRateNodeDesc>().PlayRateMultiplier = FBindableFloat(2.0f);
				ASSERT_THAT(IsNear(2.0f,
					AnimNode.GetModifiers()[0].Get<FUAFScalePlayRateNodeDesc>().PlayRateMultiplier.GetConstantValue(),
					UE_KINDA_SMALL_NUMBER));
			})
			.Then(TEXT("Remove the Scale Play Rate modifier"), [&]()
			{
				AnimNode.SetModifiers(TArray<TInstancedStruct<FUAFModifierAnimNodeDesc>>());
				ASSERT_THAT(AreEqual(0, AnimNode.GetModifiers().Num()));
			});
	}

	/*
	-------------------------------------------------------------------------
	  UE-TC-23587  UAF - Run Anim Node - Node Operations
	  Conditions: a node can be added to / removed from Run Anim Node and the
	  change is reversible (the case uses Undo/Redo in the editor; at the
	  struct level we verify the equivalent set/clear and re-set transitions).
	-------------------------------------------------------------------------
	*/
	TEST_METHOD(RunAnimNode_NodeOperations_AddRemoveReadd)
	{
		TestCommandBuilder
			.Do(TEXT("Add a node to Run Anim Node"), [&]()
			{
				AnimNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());
				ASSERT_THAT(IsTrue(AnimNode.GetBase().IsValid()));
			})
			.Then(TEXT("Remove the node from Run Anim Node"), [&]()
			{
				AnimNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>());
				ASSERT_THAT(IsFalse(AnimNode.GetBase().IsValid()));
			})
			.Then(TEXT("Re-add the node (reversibility of the operation)"), [&]()
			{
				AnimNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());
				ASSERT_THAT(IsTrue(AnimNode.GetBase().IsValid()));
				ASSERT_THAT(IsTrue(AnimNode.GetBase().GetScriptStruct() == FUAFSequencePlayerNodeDesc::StaticStruct()));
			});
	}
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
