// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AnimGraphNode_RL5.h"
#include "RL5AnimBlueprintBuilder.h"
#include "RL5AnimNodeFixture.h"
#include "RL5AuthoredRig.h"

#include "CoreMinimal.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimCurveTypes.h"
#include "Animation/AnimNode_LinkedInputPose.h"
#include "BoneContainer.h"
#include "Containers/ArrayView.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Logging/TokenizedMessage.h"
#include "Misc/AutomationTest.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5AnimGraphNodeEvaluatesInACompiledAnimBlueprint,
	"RigLogic5.RL5.AnimGraphNode.EvaluatesInACompiledAnimBlueprint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRL5AnimGraphNodeEvaluatesInACompiledAnimBlueprint::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::Tests;

	FAnimNodeFixture Fixture;
	if (!Fixture.BuildMesh(*this, true))
	{
		return false;
	}
	const TStrongObjectPtr<UAnimBlueprint> Blueprint(UE::RL5Developer::Tests::MakeBlueprint(*this, Fixture.Skeleton.Get(), UAnimGraphNode_RL5::StaticClass()));
	if (!Blueprint.IsValid())
	{
		return false;
	}
	Fixture.BuildComponent(Blueprint->GeneratedClass);

	// The pose and the curves of the graph before the node, as a post process instance receives them.
	FAnimNode_LinkedInputPose* Input = Fixture.AnimInstance->GetLinkedInputPoseNode();
	TestNotNull(TEXT("the compiled anim blueprint has its input pose"), Input);
	if (Input == nullptr)
	{
		return false;
	}
	const auto Tick = [&Fixture, Input](TConstArrayView<float> Curves)
	{
		const FBoneContainer& RequiredBones = Fixture.AnimInstance->GetRequiredBonesOnAnyThread();
		Input->CachedInputPose.ResetToRefPose(RequiredBones);
		Input->CachedInputCurve.InitFrom(RequiredBones);
		for (int32 Control = 0; Control < Curves.Num(); ++Control)
		{
			Input->CachedInputCurve.Set(FAuthoredRig::ControlCurves()[Control], Curves[Control]);
		}
		Input->bIsCachedInputPoseInitialized = true;
		Fixture.Tick();
	};

	FAnimNodeFixture::FExpected Expected;
	const float Zero[FAuthoredRig::NumControls] = {0.0f, 0.0f};
	Tick(TConstArrayView<float>());
	if (!Fixture.Expect(*this, Zero, Expected))
	{
		return false;
	}
	Fixture.TestIsExpected(*this, TEXT("no input curve"), Expected);
	const TArray<FTransform> Rest = Fixture.BoneSpace;

	// The graph's curves drive the rig; a curve past its range is read clamped.
	const float Curves[FAuthoredRig::NumControls] = {2.0f, 0.25f};
	const float Values[FAuthoredRig::NumControls] = {1.0f, 0.25f};
	Tick(Curves);
	if (!Fixture.Expect(*this, Values, Expected))
	{
		return false;
	}
	Fixture.TestIsExpected(*this, TEXT("curves from the graph"), Expected);
	TestFalse(TEXT("the graph's curves move the jaw"), Fixture.BoneSpace[1].Equals(Rest[1], 1.0e-3));
	TestTrue(TEXT("literal: the jaw's translation"), Fixture.BoneSpace[1].GetTranslation() == FVector(0.0, 1.5, 2.0));
	const UE::Anim::FCurveElement* Curve = Fixture.FindCurve(FAuthoredRig::MorphTargetCurves()[1]);
	TestTrue(TEXT("literal: the second morph target curve"), Curve != nullptr && Curve->Value == 0.25f);
	return true;
}

// A compile warns once, naming the mesh, where the mesh the blueprint previews on carries no DNA3 asset; it warns
// not where the mesh carries one, nor where the blueprint previews on no mesh.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRL5AnimGraphNodeACompileWarnsWhereTheMeshNamesNoDNA3Asset,
	"RigLogic5.RL5.AnimGraphNode.ACompileWarnsWhereTheMeshNamesNoDNA3Asset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRL5AnimGraphNodeACompileWarnsWhereTheMeshNamesNoDNA3Asset::RunTest(const FString& Parameters)
{
	using namespace UE::RL5Module::Tests;

	// The node's warnings of one compile over a mesh built with or without its DNA3 asset, previewed on or not;
	// INDEX_NONE where the blueprint is not made.
	const auto NumNodeWarnings = [this](bool bAttachAsset, bool bPreviewed)
	{
		FAnimNodeFixture Fixture;
		if (!Fixture.BuildMesh(*this, bAttachAsset))
		{
			return int32(INDEX_NONE);
		}
		const TStrongObjectPtr<UAnimBlueprint> Blueprint(UE::RL5Developer::Tests::MakeBlueprint(*this, Fixture.Skeleton.Get(), UAnimGraphNode_RL5::StaticClass()));
		if (!Blueprint.IsValid())
		{
			return int32(INDEX_NONE);
		}
		if (bPreviewed)
		{
			Blueprint->SetPreviewMesh(Fixture.Mesh.Get(), false);
		}
		FCompilerResultsLog Results;
		Results.bSilentMode = true;
		FKismetEditorUtilities::CompileBlueprint(Blueprint.Get(), EBlueprintCompileOptions::None, &Results);
		int32 Num = 0;
		for (const TSharedRef<FTokenizedMessage>& Message : Results.Messages)
		{
			const FString Text = Message->ToText().ToString();
			Num += Message->GetSeverity() == EMessageSeverity::Warning && Text.Contains(TEXT("carries none")) && Text.Contains(Fixture.Mesh->GetName()) ? 1 : 0;
		}
		return Num;
	};
	TestEqual(TEXT("a mesh carrying no DNA3 asset is warned of once, by name"), NumNodeWarnings(false, true), 1);
	TestEqual(TEXT("a mesh carrying one is not"), NumNodeWarnings(true, true), 0);
	TestEqual(TEXT("nor is a blueprint that previews on no mesh"), NumNodeWarnings(false, false), 0);
	return true;
}

#endif
