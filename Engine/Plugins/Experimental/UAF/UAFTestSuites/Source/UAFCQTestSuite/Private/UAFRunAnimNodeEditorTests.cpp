// Copyright Epic Games, Inc. All Rights Reserved.

// =============================================================================
// Run Anim Node - EDITOR-DRIVEN, window-visible verification (UAF / AnimNext).
//
// Companion to UAFRunAnimNodeTests.cpp (headless struct tests). The classes here
// are split by AnimNode use-case group, one TEST_CLASS per group:
//
//   FRunAnimNodeAssetPlayerEditorTests  - Sequence / Blend Space / Asset / Chooser players
//   FRunAnimNodeBlendEditorTests        - Two Way Blend / Blend By Bool / Blend Layer / Blend Stack
//   FRunAnimNodeModifierEditorTests     - Scale Play Rate / Offset Root Bone / Steering / Cache Pose / Push Cached Pose
//   FRunAnimNodeAdditiveEditorTests     - Apply Additive / Make Dynamic Additive / Make And Cache Additive Pose
//   FRunAnimNodeTransitionEditorTests   - Simple / Blend Profile / Dead Blend / Freeze Blend / Inertial Blend
//
// Each case mirrors FUAFFunctionManagementTests: it creates a real (transient)
// UUAFSystem asset, OPENS its asset editor so a window populates, adds a
// RigUnit_RunAnimNode_v2 unit via the RigVM controller, builds an
// FUAFAnimNodeDescEx for that group's node, ExportText's it onto the unit's
// "AnimNode" input pin via SetPinDefaultValue and asserts the pin default names
// the configured struct - so a human can VISUALLY confirm the assignment in the
// open editor.
//
// Window lifetime: mirroring FAnimNextAnimationGraphTests, the opened editor is
// deliberately NOT closed after each case - there is no AFTER_EACH. The asset is
// transient and is never saved, so leaving the window open costs no on-disk bloat
// and lets a human confirm each configured node by eye. The transient assets are
// reclaimed by ordinary GC once the process tears down.
//
// -----------------------------------------------------------------------------
// BUILD DEPENDENCY REQUIRED in Source/UAFCQTestSuite/UAFCQTestSuite.Build.cs
// (PrivateDependencyModuleNames): "UAFAnimNode" and "UAFChooser". UnrealEd /
// RigVM / RigVMDeveloper / UAFEditor / UAFUncookedOnly are already present.
// -----------------------------------------------------------------------------
//
// Authoring rules honoured throughout (see project memory uaf-cqtest-authoring):
//  * TInstancedStruct<Base>::Make<FDerived>(Value) - ALWAYS explicit <FDerived>;
//    bare Make(Value) slices the derived struct down to its base.
//  * Descs whose CreateInstance lacks UE_API (Simple/BlendProfile/DeadBlend/
//    FreezeBlend/Inertial transitions, Offset Root Bone, Steering) are built via
//    InitializeAsScriptStruct + GetMutable<> - constructing them concretely would
//    emit an un-exported vtable and fail to link (LNK2001).
//  * CQTest has no float AreEqual -> IsNear(Expected, Actual, UE_KINDA_SMALL_NUMBER).
//  * All state shared across .Do()/.Then() steps is a TEST_CLASS member (latent
//    lambdas run after the method body returns; method-locals would dangle).
//  * Local names are kept distinct from member names (C4458 is an error here).
// =============================================================================

#if WITH_DEV_AUTOMATION_TESTS
#if WITH_EDITOR

#include "CQTest.h"
#include "StructUtils/InstancedStruct.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFTransitionDesc.h"
#include "UAF/AnimNodes/UAFSequencePlayerNode.h"
#include "UAF/AnimNodes/UAFBlendSpacePlayerNode.h"
#include "UAF/AnimNodes/UAFAssetPlayerNode.h"
#include "UAF/AnimNodes/UAFTwoWayBlendNode.h"
#include "UAF/AnimNodes/UAFBlendByBoolNode.h"
#include "UAF/AnimNodes/UAFBlendLayerNode.h"
#include "UAF/AnimNodes/UAFApplyAdditiveNode.h"
#include "UAF/AnimNodes/UAFMakeDynamicAdditiveNode.h"
#include "UAF/AnimNodes/UAFMakeAndCacheAdditivePoseNode.h"
#include "UAF/AnimNodes/UAFScalePlayRateNode.h"
#include "UAF/AnimNodes/UAFOffsetRootBoneNode.h"
#include "UAF/AnimNodes/UAFSteeringNode.h"
#include "UAF/AnimNodes/UAFCachePoseNode.h"
#include "UAF/AnimNodes/UAFPushCachedPoseNode.h"
#include "UAF/AnimNodes/UAFSimpleTransitionNode.h"
#include "UAF/AnimNodes/UAFBlendProfileTransitionNode.h"
#include "UAF/AnimNodes/UAFDeadBlendTransitionNode.h"
#include "UAF/AnimNodes/UAFFreezeBlendTransitionNode.h"
#include "UAF/AnimNodes/UAFInertialBlendTransitionNode.h"
#include "UAF/AnimNodes/UAFTimedTransitionNode.h"
#include "BindableValue/UAFBindableTypes.h"
#include "AnimNode/UAFChooserPlayerNode.h"
#include "UAFTestsUtilities.h"
#include "UAFTestBlueprintLibrary.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "RigVMModel/RigVMController.h"
#include "RigVMModel/RigVMGraph.h"
#include "RigVMModel/RigVMPin.h"
#include "RigVMModel/Nodes/RigVMUnitNode.h"
#include "Module/AnimNextModule.h"        
#include "Module/AnimNextModuleFactory.h" 
#include "Math/Vector2D.h"

using namespace UE::UAF;

// =============================================================================
// ASSET PLAYERS - Sequence Player / Blend Space Player / Asset Player / Chooser Player
// =============================================================================
TEST_CLASS(FRunAnimNodeAssetPlayerEditorTests, "Animation.UAF.Functional")
{
	UUAFSystem* AnimNextAsset = nullptr;
	UAssetEditorSubsystem* AssetEditorSubsystem = nullptr;
	URigVMController* Controller = nullptr;
	URigVMGraph* ControllerGraph = nullptr;

	const FString RunAnimNodeName = TEXT("RunAnimNode");
	const FString RunAnimNodeStructPath = TEXT("/Script/UAFAnimNode.RigUnit_RunAnimNode_v2");

	BEFORE_EACH()
	{
		AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		ASSERT_THAT(IsNotNull(AssetEditorSubsystem));
	}

	// UE-TC-23588 (editor view) - Sequence Player base; exercises LoopMode + StartTime.
	TEST_METHOD(RunAnimNode_SequencePlayer_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeSequencePlayerVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin with a Sequence Player base node"), [&]()
			{
				FUAFSequencePlayerNodeDesc PlayerDesc;
				PlayerDesc.LoopMode = EAnimAssetLoopMode::ForceNonLoop;
				PlayerDesc.StartTime = 5.0f;

				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>(PlayerDesc));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Sequence Player desc"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("SequencePlayer")))); });
	}

	// Blend Space Player base; exercises XAxisSamplePoint + StartPosition (FBindableFloat).
	TEST_METHOD(RunAnimNode_BlendSpacePlayer_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeBlendSpacePlayerVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin with a Blend Space Player base node"), [&]()
			{
				FUAFBlendSpacePlayerNodeDesc PlayerDesc;
				PlayerDesc.XAxisSamplePoint = FBindableFloat(0.5f);
				PlayerDesc.StartPosition = FBindableFloat(0.1f);

				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFBlendSpacePlayerNodeDesc>(PlayerDesc));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Blend Space Player desc"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("BlendSpacePlayer")))); });
	}

	// Asset Player base; the asset binding selects a player node by type at runtime.
	TEST_METHOD(RunAnimNode_AssetPlayer_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeAssetPlayerVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin with an Asset Player base node"), [&]()
			{
				FUAFAssetPlayerNodeDesc PlayerDesc;
				PlayerDesc.EvaluationFrequency = EBlendStackEvaluationFrequency::OnUpdate;

				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFAssetPlayerNodeDesc>(PlayerDesc));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Asset Player desc"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("AssetPlayer")))); });
	}

	// UE-TC-23589 (editor view) - Chooser Player base; exercises EvaluationFrequency.
	TEST_METHOD(RunAnimNode_ChooserPlayer_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeChooserPlayerVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin with a Chooser Player base node"), [&]()
			{
				UE::UAF::Chooser::FUAFChooserPlayerNodeDesc PlayerDesc;
				PlayerDesc.EvaluationFrequency = EChooserEvaluationFrequency::OnInitialUpdate;

				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<UE::UAF::Chooser::FUAFChooserPlayerNodeDesc>(PlayerDesc));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Chooser Player desc"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("ChooserPlayer")))); });
	}

protected:
	void CreateAnimNextSystem(const FString& InAssetName)
	{
		const TSubclassOf<UUAFSystemFactory> SystemFactoryClass = UUAFSystemFactory::StaticClass();
		UObject* FactoryObject = UAFTestsUtilities::CreateFactoryObject(
			NewObject<UUAFSystemFactory>(GetTransientPackage(), SystemFactoryClass.Get()),
			UUAFSystem::StaticClass(), InAssetName);
		AnimNextAsset = CastChecked<UUAFSystem>(FactoryObject);
		ASSERT_THAT(IsNotNull(AnimNextAsset));
		ASSERT_THAT(IsTrue(AssetEditorSubsystem->OpenEditorForAsset(AnimNextAsset)));
	}

	void ResolveController()
	{
		Controller = UUAFTestBlueprintLibrary::GetControllerByName(AnimNextAsset, TEXT("RigVMGraph"));
		ASSERT_THAT(IsNotNull(Controller));
		ControllerGraph = Controller->GetGraph();
		ASSERT_THAT(IsNotNull(ControllerGraph));
	}

	void AddRunAnimNodeUnit()
	{
		URigVMUnitNode* RunAnimNode = Controller->AddUnitNodeFromStructPath(
			RunAnimNodeStructPath, TEXT("Execute"), FVector2D(-170.0, 396.0), RunAnimNodeName);
		ASSERT_THAT(IsNotNull(RunAnimNode));
		ASSERT_THAT(IsNotNull(ControllerGraph->FindNodeByName(FName(*RunAnimNodeName))));
	}

	bool SetAnimNodePin(const FUAFAnimNodeDescEx& InDescEx)
	{
		URigVMNode* Node = ControllerGraph->FindNodeByName(FName(*RunAnimNodeName));
		if (!Node) { return false; }
		URigVMPin* AnimNodePin = Node->FindPin(TEXT("AnimNode"));
		if (!AnimNodePin) { return false; }

		FString DescText;
		FUAFAnimNodeDescEx::StaticStruct()->ExportText(DescText, &InDescEx, nullptr, nullptr, PPF_None, nullptr, true);
		return Controller->SetPinDefaultValue(AnimNodePin->GetPinPath(), DescText);
	}

	bool AnimNodePinContains(const FString& InFragment)
	{
		URigVMNode* Node = ControllerGraph->FindNodeByName(FName(*RunAnimNodeName));
		if (!Node) { return false; }
		URigVMPin* AnimNodePin = Node->FindPin(TEXT("AnimNode"));
		if (!AnimNodePin) { return false; }
		return AnimNodePin->GetDefaultValue().Contains(InFragment);
	}
};

// =============================================================================
// BLENDS - Two Way Blend / Blend By Bool / Blend Layer / Blend Stack
// =============================================================================
TEST_CLASS(FRunAnimNodeBlendEditorTests, "Animation.UAF.Functional")
{
	UUAFSystem* AnimNextAsset = nullptr;
	UAssetEditorSubsystem* AssetEditorSubsystem = nullptr;
	URigVMController* Controller = nullptr;
	URigVMGraph* ControllerGraph = nullptr;

	const FString RunAnimNodeName = TEXT("RunAnimNode");
	const FString RunAnimNodeStructPath = TEXT("/Script/UAFAnimNode.RigUnit_RunAnimNode_v2");

	BEFORE_EACH()
	{
		AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		ASSERT_THAT(IsNotNull(AssetEditorSubsystem));
	}

	// UE-TC-23774 (editor view) - Two Way Blend with Alpha 0.5 and two Sequence Player inputs.
	TEST_METHOD(RunAnimNode_TwoWayBlend_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeTwoWayBlendVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin with a Two Way Blend base node"), [&]()
			{
				FUAFTwoWayBlendDesc BlendDesc;
				BlendDesc.Alpha = FBindableFloat(0.5f);
				BlendDesc.InputA.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());
				BlendDesc.InputB.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());

				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFTwoWayBlendDesc>(BlendDesc));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Two Way Blend desc"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("TwoWayBlend")))); });
	}

	// UE-TC-23570 (editor view) - Blend By Bool with True/False children + Simple Transition.
	TEST_METHOD(RunAnimNode_BlendByBool_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeBlendByBoolVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin with a Blend By Bool base node"), [&]()
			{
				FUAFBlendByBoolNodeDesc BlendDesc;
				BlendDesc.BoolValue = FBindableBool(true);
				BlendDesc.TrueNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());
				BlendDesc.FalseNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());

				// FUAFSimpleTransitionDesc::CreateInstance lacks UE_API -> reflection path.
				TInstancedStruct<FUAFTransitionDesc> TransitionInstance;
				TransitionInstance.InitializeAsScriptStruct(FUAFSimpleTransitionDesc::StaticStruct());
				FUAFSimpleTransitionDesc& SimpleTransition = TransitionInstance.GetMutable<FUAFSimpleTransitionDesc>();
				SimpleTransition.Duration = 1.0f;
				SimpleTransition.BlendOption = EAlphaBlendOption::Linear;
				BlendDesc.Transition = TransitionInstance;

				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFBlendByBoolNodeDesc>(BlendDesc));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Blend By Bool desc"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("BlendByBool")))); });
	}

	// Blend Layer with weight 0.5, Base/Layer Sequence Player children and Cubic blend.
	TEST_METHOD(RunAnimNode_BlendLayer_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeBlendLayerVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin with a Blend Layer base node"), [&]()
			{
				FUAFBlendLayerNodeDesc BlendDesc;
				BlendDesc.LayerNodeWeight = FBindableFloat(0.5f);
				BlendDesc.BaseNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());
				BlendDesc.LayerNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());
				BlendDesc.BlendOption = EAlphaBlendOption::Cubic;

				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFBlendLayerNodeDesc>(BlendDesc));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Blend Layer desc"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("BlendLayer")))); });
	}

	// Blend Stack has NO public desc struct (FUAFBlendStackNode is a runtime-only helper,
	// the base of FUAFBlendByBoolNode). Its editor-configurable surface is Blend By Bool,
	// covered above. This case only verifies the Run Anim Node + AnimNode pin are present.
	TEST_METHOD(RunAnimNode_BlendStack_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeBlendStackVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Verify the Run Anim Node unit exposes a configurable AnimNode pin"), [&]()
			{
				URigVMNode* Node = ControllerGraph->FindNodeByName(FName(*RunAnimNodeName));
				ASSERT_THAT(IsNotNull(Node));
				URigVMPin* AnimNodePin = Node->FindPin(TEXT("AnimNode"));
				ASSERT_THAT(IsNotNull(AnimNodePin));
			});
	}

protected:
	void CreateAnimNextSystem(const FString& InAssetName)
	{
		const TSubclassOf<UUAFSystemFactory> SystemFactoryClass = UUAFSystemFactory::StaticClass();
		UObject* FactoryObject = UAFTestsUtilities::CreateFactoryObject(
			NewObject<UUAFSystemFactory>(GetTransientPackage(), SystemFactoryClass.Get()),
			UUAFSystem::StaticClass(), InAssetName);
		AnimNextAsset = CastChecked<UUAFSystem>(FactoryObject);
		ASSERT_THAT(IsNotNull(AnimNextAsset));
		ASSERT_THAT(IsTrue(AssetEditorSubsystem->OpenEditorForAsset(AnimNextAsset)));
	}

	void ResolveController()
	{
		Controller = UUAFTestBlueprintLibrary::GetControllerByName(AnimNextAsset, TEXT("RigVMGraph"));
		ASSERT_THAT(IsNotNull(Controller));
		ControllerGraph = Controller->GetGraph();
		ASSERT_THAT(IsNotNull(ControllerGraph));
	}

	void AddRunAnimNodeUnit()
	{
		URigVMUnitNode* RunAnimNode = Controller->AddUnitNodeFromStructPath(
			RunAnimNodeStructPath, TEXT("Execute"), FVector2D(-170.0, 396.0), RunAnimNodeName);
		ASSERT_THAT(IsNotNull(RunAnimNode));
		ASSERT_THAT(IsNotNull(ControllerGraph->FindNodeByName(FName(*RunAnimNodeName))));
	}

	bool SetAnimNodePin(const FUAFAnimNodeDescEx& InDescEx)
	{
		URigVMNode* Node = ControllerGraph->FindNodeByName(FName(*RunAnimNodeName));
		if (!Node) { return false; }
		URigVMPin* AnimNodePin = Node->FindPin(TEXT("AnimNode"));
		if (!AnimNodePin) { return false; }

		FString DescText;
		FUAFAnimNodeDescEx::StaticStruct()->ExportText(DescText, &InDescEx, nullptr, nullptr, PPF_None, nullptr, true);
		return Controller->SetPinDefaultValue(AnimNodePin->GetPinPath(), DescText);
	}

	bool AnimNodePinContains(const FString& InFragment)
	{
		URigVMNode* Node = ControllerGraph->FindNodeByName(FName(*RunAnimNodeName));
		if (!Node) { return false; }
		URigVMPin* AnimNodePin = Node->FindPin(TEXT("AnimNode"));
		if (!AnimNodePin) { return false; }
		return AnimNodePin->GetDefaultValue().Contains(InFragment);
	}
};

// =============================================================================
// MODIFIERS - Scale Play Rate / Offset Root Bone / Steering / Cache Pose / Push Cached Pose
// (Push Cached Pose is a BASE node, not a modifier - configured via SetBase.)
// =============================================================================
TEST_CLASS(FRunAnimNodeModifierEditorTests, "Animation.UAF.Functional")
{
	UUAFSystem* AnimNextAsset = nullptr;
	UAssetEditorSubsystem* AssetEditorSubsystem = nullptr;
	URigVMController* Controller = nullptr;
	URigVMGraph* ControllerGraph = nullptr;

	const FString RunAnimNodeName = TEXT("RunAnimNode");
	const FString RunAnimNodeStructPath = TEXT("/Script/UAFAnimNode.RigUnit_RunAnimNode_v2");

	BEFORE_EACH()
	{
		AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		ASSERT_THAT(IsNotNull(AssetEditorSubsystem));
	}

	// UE-TC-23569 (editor view) - Scale Play Rate modifier (x0.5) on a Sequence Player base.
	TEST_METHOD(RunAnimNode_ScalePlayRate_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeScalePlayRateVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin: Sequence Player base + Scale Play Rate modifier"), [&]()
			{
				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());

				FUAFScalePlayRateNodeDesc ModifierDesc;
				ModifierDesc.PlayRateMultiplier = FBindableFloat(0.5f);
				DescEx.AddModifier(TInstancedStruct<FUAFModifierAnimNodeDesc>::Make<FUAFScalePlayRateNodeDesc>(ModifierDesc));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Scale Play Rate modifier"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("ScalePlayRate")))); });
	}

	// Offset Root Bone modifier. CreateInstance lacks UE_API -> reflection path.
	TEST_METHOD(RunAnimNode_OffsetRootBone_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeOffsetRootBoneVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin: Sequence Player base + Offset Root Bone modifier"), [&]()
			{
				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());

				TInstancedStruct<FUAFModifierAnimNodeDesc> ModifierInstance;
				ModifierInstance.InitializeAsScriptStruct(FUAFOffsetRootBoneNodeDesc::StaticStruct());
				FUAFOffsetRootBoneNodeDesc& ModifierDesc = ModifierInstance.GetMutable<FUAFOffsetRootBoneNodeDesc>();
				ModifierDesc.Alpha = FBindableFloat(0.75f);
				ModifierDesc.TranslationSmoothingTime = FBindableFloat(0.25f);
				DescEx.AddModifier(ModifierInstance);
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Offset Root Bone modifier"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("OffsetRootBone")))); });
	}

	// Steering modifier. CreateInstance lacks UE_API -> reflection path.
	TEST_METHOD(RunAnimNode_Steering_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeSteeringVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin: Sequence Player base + Steering modifier"), [&]()
			{
				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());

				TInstancedStruct<FUAFModifierAnimNodeDesc> ModifierInstance;
				ModifierInstance.InitializeAsScriptStruct(FUAFSteeringNodeDesc::StaticStruct());
				FUAFSteeringNodeDesc& ModifierDesc = ModifierInstance.GetMutable<FUAFSteeringNodeDesc>();
				ModifierDesc.Alpha = FBindableFloat(0.5f);
				ModifierDesc.ProceduralTargetTime = FBindableFloat(0.3f);
				DescEx.AddModifier(ModifierInstance);
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Steering modifier"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("Steering")))); });
	}

	// Cache Pose modifier. CreateInstance has UE_API -> direct construction.
	TEST_METHOD(RunAnimNode_CachePose_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeCachePoseVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin: Sequence Player base + Cache Pose modifier"), [&]()
			{
				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());

				FUAFCachePoseNodeDesc ModifierDesc;
				ModifierDesc.CachedPoseName = FBindableName(FName(TEXT("CachedPose")));
				ModifierDesc.bPushBackOntoStack = true;
				DescEx.AddModifier(TInstancedStruct<FUAFModifierAnimNodeDesc>::Make<FUAFCachePoseNodeDesc>(ModifierDesc));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Cache Pose modifier"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("CachePose")))); });
	}

	// Push Cached Pose is a BASE node (FUAFAnimNodeDesc) - configured via SetBase.
	TEST_METHOD(RunAnimNode_PushCachedPose_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodePushCachedPoseVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin with a Push Cached Pose base node"), [&]()
			{
				FUAFPushCachedPoseNodeDesc BaseDesc;
				BaseDesc.CachedPoseName = FBindableName(FName(TEXT("CachedPose")));

				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFPushCachedPoseNodeDesc>(BaseDesc));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Push Cached Pose base node"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("PushCachedPose")))); });
	}

protected:
	void CreateAnimNextSystem(const FString& InAssetName)
	{
		const TSubclassOf<UUAFSystemFactory> SystemFactoryClass = UUAFSystemFactory::StaticClass();
		UObject* FactoryObject = UAFTestsUtilities::CreateFactoryObject(
			NewObject<UUAFSystemFactory>(GetTransientPackage(), SystemFactoryClass.Get()),
			UUAFSystem::StaticClass(), InAssetName);
		AnimNextAsset = CastChecked<UUAFSystem>(FactoryObject);
		ASSERT_THAT(IsNotNull(AnimNextAsset));
		ASSERT_THAT(IsTrue(AssetEditorSubsystem->OpenEditorForAsset(AnimNextAsset)));
	}

	void ResolveController()
	{
		Controller = UUAFTestBlueprintLibrary::GetControllerByName(AnimNextAsset, TEXT("RigVMGraph"));
		ASSERT_THAT(IsNotNull(Controller));
		ControllerGraph = Controller->GetGraph();
		ASSERT_THAT(IsNotNull(ControllerGraph));
	}

	void AddRunAnimNodeUnit()
	{
		URigVMUnitNode* RunAnimNode = Controller->AddUnitNodeFromStructPath(
			RunAnimNodeStructPath, TEXT("Execute"), FVector2D(-170.0, 396.0), RunAnimNodeName);
		ASSERT_THAT(IsNotNull(RunAnimNode));
		ASSERT_THAT(IsNotNull(ControllerGraph->FindNodeByName(FName(*RunAnimNodeName))));
	}

	bool SetAnimNodePin(const FUAFAnimNodeDescEx& InDescEx)
	{
		URigVMNode* Node = ControllerGraph->FindNodeByName(FName(*RunAnimNodeName));
		if (!Node) { return false; }
		URigVMPin* AnimNodePin = Node->FindPin(TEXT("AnimNode"));
		if (!AnimNodePin) { return false; }

		FString DescText;
		FUAFAnimNodeDescEx::StaticStruct()->ExportText(DescText, &InDescEx, nullptr, nullptr, PPF_None, nullptr, true);
		return Controller->SetPinDefaultValue(AnimNodePin->GetPinPath(), DescText);
	}

	bool AnimNodePinContains(const FString& InFragment)
	{
		URigVMNode* Node = ControllerGraph->FindNodeByName(FName(*RunAnimNodeName));
		if (!Node) { return false; }
		URigVMPin* AnimNodePin = Node->FindPin(TEXT("AnimNode"));
		if (!AnimNodePin) { return false; }
		return AnimNodePin->GetDefaultValue().Contains(InFragment);
	}
};

// =============================================================================
// ADDITIVES - Apply Additive / Make Dynamic Additive / Make And Cache Additive Pose
//
// UE-TC-23571 ("Apply Additives") was MANUAL-ONLY before; these cases add
// editor-time CONSTRUCTION coverage. The PIE additive-sync visual behaviour
// (Mesh vs Local space playback) remains MANUAL - see UAFRunAnimNodeTests.cpp.
// =============================================================================
TEST_CLASS(FRunAnimNodeAdditiveEditorTests, "Animation.UAF.Functional")
{
	UUAFSystem* AnimNextAsset = nullptr;
	UAssetEditorSubsystem* AssetEditorSubsystem = nullptr;
	URigVMController* Controller = nullptr;
	URigVMGraph* ControllerGraph = nullptr;

	const FString RunAnimNodeName = TEXT("RunAnimNode");
	const FString RunAnimNodeStructPath = TEXT("/Script/UAFAnimNode.RigUnit_RunAnimNode_v2");

	BEFORE_EACH()
	{
		AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		ASSERT_THAT(IsNotNull(AssetEditorSubsystem));
	}

	// UE-TC-23571 (editor-construction) - Apply Additive: Base + Additive Sequence Players, weight 0.5.
	TEST_METHOD(RunAnimNode_ApplyAdditive_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeApplyAdditiveVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin with an Apply Additive base node"), [&]()
			{
				FUAFApplyAdditiveNodeDesc AdditiveDesc;
				AdditiveDesc.AdditiveWeight = FBindableFloat(0.5f);
				AdditiveDesc.BaseNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());
				AdditiveDesc.AdditiveNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());

				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFApplyAdditiveNodeDesc>(AdditiveDesc));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Apply Additive desc"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("ApplyAdditive")))); });
	}

	// UE-TC-23571 (editor-construction) - Make Dynamic Additive: Base + Source, mesh-space.
	TEST_METHOD(RunAnimNode_MakeDynamicAdditive_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeMakeDynamicAdditiveVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin with a Make Dynamic Additive base node"), [&]()
			{
				FUAFMakeDynamicAdditiveNodeDesc DynAdditiveDesc;
				DynAdditiveDesc.bMeshSpaceAdditive = true;
				DynAdditiveDesc.BaseNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());
				DynAdditiveDesc.SourceNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());

				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFMakeDynamicAdditiveNodeDesc>(DynAdditiveDesc));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Make Dynamic Additive desc"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("MakeDynamicAdditive")))); });
	}

	// UE-TC-23571 (editor-construction) - Make And Cache Additive Pose (a modifier).
	TEST_METHOD(RunAnimNode_MakeAndCacheAdditivePose_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeMakeAndCacheAdditivePoseVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin: Sequence Player base + Make And Cache Additive Pose modifier"), [&]()
			{
				FUAFMakeAndCacheAdditivePoseNodeDesc ModifierDesc;
				ModifierDesc.AdditiveCachedPoseName = FBindableName(FName(TEXT("AdditiveResult")));
				ModifierDesc.CachedPoseName = FBindableName(FName(TEXT("BasePose")));
				ModifierDesc.CachedPoseMakeAdditiveRole = EUAFMakeDynamicAdditivePoseRole::Source;
				ModifierDesc.bCreateMeshSpaceAdditive = true;
				ModifierDesc.bKeepPoseOnStack = true;

				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());
				DescEx.AddModifier(TInstancedStruct<FUAFModifierAnimNodeDesc>::Make<FUAFMakeAndCacheAdditivePoseNodeDesc>(ModifierDesc));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Make And Cache Additive Pose modifier"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("MakeAndCacheAdditivePose")))); });
	}

protected:
	void CreateAnimNextSystem(const FString& InAssetName)
	{
		const TSubclassOf<UUAFSystemFactory> SystemFactoryClass = UUAFSystemFactory::StaticClass();
		UObject* FactoryObject = UAFTestsUtilities::CreateFactoryObject(
			NewObject<UUAFSystemFactory>(GetTransientPackage(), SystemFactoryClass.Get()),
			UUAFSystem::StaticClass(), InAssetName);
		AnimNextAsset = CastChecked<UUAFSystem>(FactoryObject);
		ASSERT_THAT(IsNotNull(AnimNextAsset));
		ASSERT_THAT(IsTrue(AssetEditorSubsystem->OpenEditorForAsset(AnimNextAsset)));
	}

	void ResolveController()
	{
		Controller = UUAFTestBlueprintLibrary::GetControllerByName(AnimNextAsset, TEXT("RigVMGraph"));
		ASSERT_THAT(IsNotNull(Controller));
		ControllerGraph = Controller->GetGraph();
		ASSERT_THAT(IsNotNull(ControllerGraph));
	}

	void AddRunAnimNodeUnit()
	{
		URigVMUnitNode* RunAnimNode = Controller->AddUnitNodeFromStructPath(
			RunAnimNodeStructPath, TEXT("Execute"), FVector2D(-170.0, 396.0), RunAnimNodeName);
		ASSERT_THAT(IsNotNull(RunAnimNode));
		ASSERT_THAT(IsNotNull(ControllerGraph->FindNodeByName(FName(*RunAnimNodeName))));
	}

	bool SetAnimNodePin(const FUAFAnimNodeDescEx& InDescEx)
	{
		URigVMNode* Node = ControllerGraph->FindNodeByName(FName(*RunAnimNodeName));
		if (!Node) { return false; }
		URigVMPin* AnimNodePin = Node->FindPin(TEXT("AnimNode"));
		if (!AnimNodePin) { return false; }

		FString DescText;
		FUAFAnimNodeDescEx::StaticStruct()->ExportText(DescText, &InDescEx, nullptr, nullptr, PPF_None, nullptr, true);
		return Controller->SetPinDefaultValue(AnimNodePin->GetPinPath(), DescText);
	}

	bool AnimNodePinContains(const FString& InFragment)
	{
		URigVMNode* Node = ControllerGraph->FindNodeByName(FName(*RunAnimNodeName));
		if (!Node) { return false; }
		URigVMPin* AnimNodePin = Node->FindPin(TEXT("AnimNode"));
		if (!AnimNodePin) { return false; }
		return AnimNodePin->GetDefaultValue().Contains(InFragment);
	}
};

// =============================================================================
// TRANSITIONS - Simple / Blend Profile / Dead Blend / Freeze Blend / Inertial Blend
//
// Transitions are hosted on a container's Transition member; here a Blend By Bool
// (with Sequence Player True/False children) hosts each transition under test. All
// transition descs' CreateInstance lacks UE_API, so each is built via
// InitializeAsScriptStruct + GetMutable.
// =============================================================================
TEST_CLASS(FRunAnimNodeTransitionEditorTests, "Animation.UAF.Functional")
{
	UUAFSystem* AnimNextAsset = nullptr;
	UAssetEditorSubsystem* AssetEditorSubsystem = nullptr;
	URigVMController* Controller = nullptr;
	URigVMGraph* ControllerGraph = nullptr;

	const FString RunAnimNodeName = TEXT("RunAnimNode");
	const FString RunAnimNodeStructPath = TEXT("/Script/UAFAnimNode.RigUnit_RunAnimNode_v2");

	BEFORE_EACH()
	{
		AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		ASSERT_THAT(IsNotNull(AssetEditorSubsystem));
	}

	// Simple Transition - Duration 1.0, Linear, PhaseSync Continuous.
	TEST_METHOD(RunAnimNode_SimpleTransition_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeSimpleTransitionVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin: Blend By Bool hosting a Simple Transition"), [&]()
			{
				FUAFBlendByBoolNodeDesc BlendByBool = MakeBlendByBoolWithChildren();

				TInstancedStruct<FUAFTransitionDesc> TransitionInstance;
				TransitionInstance.InitializeAsScriptStruct(FUAFSimpleTransitionDesc::StaticStruct());
				FUAFSimpleTransitionDesc& Simple = TransitionInstance.GetMutable<FUAFSimpleTransitionDesc>();
				Simple.Duration = 1.0f;
				Simple.BlendOption = EAlphaBlendOption::Linear;
				Simple.PhaseSync = EUAFTimedTransitionPhaseSync::Continuous;
				BlendByBool.Transition = TransitionInstance;

				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFBlendByBoolNodeDesc>(BlendByBool));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Simple Transition struct"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("SimpleTransition")))); });
	}

	// Blend Profile Transition - inherited Duration 0.75, HermiteCubic, PhaseSync OnStart.
	TEST_METHOD(RunAnimNode_BlendProfileTransition_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeBlendProfileTransitionVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin: Blend By Bool hosting a Blend Profile Transition"), [&]()
			{
				FUAFBlendByBoolNodeDesc BlendByBool = MakeBlendByBoolWithChildren();

				TInstancedStruct<FUAFTransitionDesc> TransitionInstance;
				TransitionInstance.InitializeAsScriptStruct(FUAFBlendProfileTransitionDesc::StaticStruct());
				FUAFBlendProfileTransitionDesc& BlendProfile = TransitionInstance.GetMutable<FUAFBlendProfileTransitionDesc>();
				BlendProfile.Duration = 0.75f;
				BlendProfile.BlendOption = EAlphaBlendOption::HermiteCubic;
				BlendProfile.PhaseSync = EUAFTimedTransitionPhaseSync::OnStart;
				// BlendProfile.BlendProfile left null (no transient profile asset).
				BlendByBool.Transition = TransitionInstance;

				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFBlendByBoolNodeDesc>(BlendByBool));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Blend Profile Transition struct"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("BlendProfileTransition")))); });
	}

	// Dead Blend Transition - Duration 0.5, Cubic, PhaseSync None, default ExtrapolationSettings.
	TEST_METHOD(RunAnimNode_DeadBlendTransition_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeDeadBlendTransitionVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin: Blend By Bool hosting a Dead Blend Transition"), [&]()
			{
				FUAFBlendByBoolNodeDesc BlendByBool = MakeBlendByBoolWithChildren();

				TInstancedStruct<FUAFTransitionDesc> TransitionInstance;
				TransitionInstance.InitializeAsScriptStruct(FUAFDeadBlendTransitionDesc::StaticStruct());
				FUAFDeadBlendTransitionDesc& DeadBlend = TransitionInstance.GetMutable<FUAFDeadBlendTransitionDesc>();
				DeadBlend.Duration = 0.5f;
				DeadBlend.BlendOption = EAlphaBlendOption::Cubic;
				DeadBlend.PhaseSync = EUAFTimedTransitionPhaseSync::None;
				BlendByBool.Transition = TransitionInstance;

				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFBlendByBoolNodeDesc>(BlendByBool));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Dead Blend Transition struct"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("DeadBlendTransition")))); });
	}

	// Freeze Blend Transition - Duration 0.25, Linear, PhaseSync None.
	TEST_METHOD(RunAnimNode_FreezeBlendTransition_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeFreezeBlendTransitionVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin: Blend By Bool hosting a Freeze Blend Transition"), [&]()
			{
				FUAFBlendByBoolNodeDesc BlendByBool = MakeBlendByBoolWithChildren();

				TInstancedStruct<FUAFTransitionDesc> TransitionInstance;
				TransitionInstance.InitializeAsScriptStruct(FUAFFreezeBlendTransitionDesc::StaticStruct());
				FUAFFreezeBlendTransitionDesc& FreezeBlend = TransitionInstance.GetMutable<FUAFFreezeBlendTransitionDesc>();
				FreezeBlend.Duration = 0.25f;
				FreezeBlend.BlendOption = EAlphaBlendOption::Linear;
				FreezeBlend.PhaseSync = EUAFTimedTransitionPhaseSync::None;
				BlendByBool.Transition = TransitionInstance;

				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFBlendByBoolNodeDesc>(BlendByBool));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Freeze Blend Transition struct"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("FreezeBlendTransition")))); });
	}

	// Inertial Blend Transition - Duration 0.3, PhaseSync Continuous (no BlendOption field).
	TEST_METHOD(RunAnimNode_InertialBlendTransition_VisibleInEditor)
	{
		TestCommandBuilder
			.Do(TEXT("Create a UAF System asset and open its editor"), [&]() { CreateAnimNextSystem(TEXT("RunAnimNodeInertialBlendTransitionVisual")); })
			.Then(TEXT("Resolve the RigVM controller and graph"), [&]() { ResolveController(); })
			.Then(TEXT("Add a Run Anim Node unit node to the graph"), [&]() { AddRunAnimNodeUnit(); })
			.Then(TEXT("Configure the AnimNode pin: Blend By Bool hosting an Inertial Blend Transition"), [&]()
			{
				FUAFBlendByBoolNodeDesc BlendByBool = MakeBlendByBoolWithChildren();

				TInstancedStruct<FUAFTransitionDesc> TransitionInstance;
				TransitionInstance.InitializeAsScriptStruct(FUAFInertialBlendTransitionDesc::StaticStruct());
				FUAFInertialBlendTransitionDesc& InertialBlend = TransitionInstance.GetMutable<FUAFInertialBlendTransitionDesc>();
				InertialBlend.Duration = 0.3f;
				InertialBlend.PhaseSync = EUAFTimedTransitionPhaseSync::Continuous;
				BlendByBool.Transition = TransitionInstance;

				FUAFAnimNodeDescEx DescEx;
				DescEx.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFBlendByBoolNodeDesc>(BlendByBool));
				ASSERT_THAT(IsTrue(SetAnimNodePin(DescEx)));
			})
			.Then(TEXT("Verify the AnimNode pin names the Inertial Blend Transition struct"), [&]() { ASSERT_THAT(IsTrue(AnimNodePinContains(TEXT("InertialBlendTransition")))); });
	}

protected:
	void CreateAnimNextSystem(const FString& InAssetName)
	{
		const TSubclassOf<UUAFSystemFactory> SystemFactoryClass = UUAFSystemFactory::StaticClass();
		UObject* FactoryObject = UAFTestsUtilities::CreateFactoryObject(
			NewObject<UUAFSystemFactory>(GetTransientPackage(), SystemFactoryClass.Get()),
			UUAFSystem::StaticClass(), InAssetName);
		AnimNextAsset = CastChecked<UUAFSystem>(FactoryObject);
		ASSERT_THAT(IsNotNull(AnimNextAsset));
		ASSERT_THAT(IsTrue(AssetEditorSubsystem->OpenEditorForAsset(AnimNextAsset)));
	}

	void ResolveController()
	{
		Controller = UUAFTestBlueprintLibrary::GetControllerByName(AnimNextAsset, TEXT("RigVMGraph"));
		ASSERT_THAT(IsNotNull(Controller));
		ControllerGraph = Controller->GetGraph();
		ASSERT_THAT(IsNotNull(ControllerGraph));
	}

	void AddRunAnimNodeUnit()
	{
		URigVMUnitNode* RunAnimNode = Controller->AddUnitNodeFromStructPath(
			RunAnimNodeStructPath, TEXT("Execute"), FVector2D(-170.0, 396.0), RunAnimNodeName);
		ASSERT_THAT(IsNotNull(RunAnimNode));
		ASSERT_THAT(IsNotNull(ControllerGraph->FindNodeByName(FName(*RunAnimNodeName))));
	}

	// Builds a Blend By Bool desc with Sequence Player True/False children. The caller
	// assigns its Transition member.
	FUAFBlendByBoolNodeDesc MakeBlendByBoolWithChildren()
	{
		FUAFBlendByBoolNodeDesc BlendByBool;
		BlendByBool.BoolValue = FBindableBool(true);
		BlendByBool.TrueNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());
		BlendByBool.FalseNode.SetBase(TInstancedStruct<FUAFAnimNodeDesc>::Make<FUAFSequencePlayerNodeDesc>());
		return BlendByBool;
	}

	bool SetAnimNodePin(const FUAFAnimNodeDescEx& InDescEx)
	{
		URigVMNode* Node = ControllerGraph->FindNodeByName(FName(*RunAnimNodeName));
		if (!Node) { return false; }
		URigVMPin* AnimNodePin = Node->FindPin(TEXT("AnimNode"));
		if (!AnimNodePin) { return false; }

		FString DescText;
		FUAFAnimNodeDescEx::StaticStruct()->ExportText(DescText, &InDescEx, nullptr, nullptr, PPF_None, nullptr, true);
		return Controller->SetPinDefaultValue(AnimNodePin->GetPinPath(), DescText);
	}

	bool AnimNodePinContains(const FString& InFragment)
	{
		URigVMNode* Node = ControllerGraph->FindNodeByName(FName(*RunAnimNodeName));
		if (!Node) { return false; }
		URigVMPin* AnimNodePin = Node->FindPin(TEXT("AnimNode"));
		if (!AnimNodePin) { return false; }
		return AnimNodePin->GetDefaultValue().Contains(InFragment);
	}
};

#endif // WITH_EDITOR
#endif // WITH_DEV_AUTOMATION_TESTS
