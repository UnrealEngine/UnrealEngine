// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "AnimNode/UAFChooserPlayerNode.h"
#include "AnimNode/UAFProxyPlayerNode.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimOps/UAFNullAnimOp.h"
#include "UAFAnimChooser.h"
#include "UObject/Package.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::Chooser::PlayerNodeTests
{
	// Builds a node from the desc and updates it once. Returns the AnimOps the update produced.
	// The desc must outlive the node, the node references it.
	static TArray<FUAFAnimOp*> CreateAndUpdate(const FUAFAnimNodeDesc& Desc)
	{
		UObject* HostObject = nullptr;
		FUAFAssetInstance* VariablesOwner = nullptr;
		FUAFAnimNodeReferenceCollector GCReferences;

		FUAFAnimNodePtr Node;
		TArray<FUAFAnimOp*> AnimOps;

		{
			FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);
			Node = Desc.CreateInstance(Context);
		}

		REQUIRE(Node.IsValid());

		{
			FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.033f);
			AnimOps = UpdateGraph(Context, *Node);
		}

		// Graph destruction
		{
			FUAFAnimGraphUpdateContext Context(HostObject, VariablesOwner, GCReferences, 0.0f);
			Node = nullptr;
		}

		return AnimOps;
	}
}

// A chooser player without a chooser selects nothing. Its blend stack must still output a pose, otherwise the
// node has no child and no AnimOp, and the update validation raises an ensure.
TEST_CASE("FUAFChooserPlayerNode.WithoutChooserOutputsNullPose", "[UAF][UAFChooser][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Chooser;
	using namespace UE::UAF::Chooser::PlayerNodeTests;

	// Without an asset, the desc builds the player node instead of a selected node. OnUpdate also keeps it
	// from selecting at creation if a later change gives the desc a default asset.
	FUAFChooserPlayerNodeDesc Desc;
	Desc.EvaluationFrequencyMode = EUAFChooserEvaluationFrequency::OnUpdate;

	const TArray<FUAFAnimOp*> AnimOps = CreateAndUpdate(Desc);

	REQUIRE(AnimOps.Num() == 1);
	CHECK(AnimOps[0] == FUAFNullAnimOp::Get());
}

// A proxy player without a proxy asset selects nothing. Its blend stack must still output a pose.
TEST_CASE("FUAFProxyPlayerNode.WithoutProxyAssetOutputsNullPose", "[UAF][UAFChooser][unit][MustPass]")
{
	using namespace UE::UAF;
	using namespace UE::UAF::Chooser;
	using namespace UE::UAF::Chooser::PlayerNodeTests;

	// Without an asset, the desc builds the player node instead of a selected node. OnUpdate also keeps it
	// from selecting at creation if a later change gives the desc a default asset.
	FUAFProxyPlayerNodeDesc Desc;
	Desc.EvaluationFrequencyMode = EUAFChooserEvaluationFrequency::OnUpdate;

	const TArray<FUAFAnimOp*> AnimOps = CreateAndUpdate(Desc);

	REQUIRE(AnimOps.Num() == 1);
	CHECK(AnimOps[0] == FUAFNullAnimOp::Get());
}

// Auto takes the frequency from the chooser asset, and an explicit node setting overrides the asset.
TEST_CASE("FUAFChooserPlayerNodeDesc.ResolvesEvaluationFrequency", "[UAF][UAFChooser][unit][MustPass]")
{
	using namespace UE::UAF::Chooser;

	FUAFChooserPlayerNodeDesc Desc;
	CHECK(Desc.EvaluationFrequencyMode == EUAFChooserEvaluationFrequency::Auto);
	CHECK(Desc.GetResolvedEvaluationFrequency() == EUAFChooserEvaluationFrequency::OnCreate);

	UUAFAnimChooserTable* Chooser = NewObject<UUAFAnimChooserTable>(GetTransientPackage(), NAME_None, RF_Transient);
	REQUIRE(Chooser != nullptr);
	CHECK(Chooser->EvaluationFrequency == EUAFChooserEvaluationFrequency::OnCreate);

	Desc.Chooser = Chooser;
	CHECK(Desc.GetResolvedEvaluationFrequency() == EUAFChooserEvaluationFrequency::OnCreate);

	Chooser->EvaluationFrequency = EUAFChooserEvaluationFrequency::OnUpdate;
	CHECK(Desc.GetResolvedEvaluationFrequency() == EUAFChooserEvaluationFrequency::OnUpdate);

	Desc.EvaluationFrequencyMode = EUAFChooserEvaluationFrequency::OnCreate;
	CHECK(Desc.GetResolvedEvaluationFrequency() == EUAFChooserEvaluationFrequency::OnCreate);

	Desc.EvaluationFrequencyMode = EUAFChooserEvaluationFrequency::OnLoop;
	CHECK(Desc.GetResolvedEvaluationFrequency() == EUAFChooserEvaluationFrequency::OnLoop);

	Chooser->EvaluationFrequency = EUAFChooserEvaluationFrequency::OnLoop;
	Desc.EvaluationFrequencyMode = EUAFChooserEvaluationFrequency::Auto;
	CHECK(Desc.GetResolvedEvaluationFrequency() == EUAFChooserEvaluationFrequency::OnLoop);

	// The chooser asset hides Auto in the editor, but code can still set Auto on the asset.
	Chooser->EvaluationFrequency = EUAFChooserEvaluationFrequency::Auto;
	CHECK(Desc.GetResolvedEvaluationFrequency() == EUAFChooserEvaluationFrequency::OnCreate);

	Chooser->EvaluationFrequency = EUAFChooserEvaluationFrequency::OnCreate;
	Desc.EvaluationFrequencyMode = EUAFChooserEvaluationFrequency::OnUpdate;
	CHECK(Desc.GetResolvedEvaluationFrequency() == EUAFChooserEvaluationFrequency::OnUpdate);
}

// A proxy player has no chooser asset to read from, so Auto means OnCreate.
TEST_CASE("FUAFProxyPlayerNodeDesc.AutoEvaluatesOnCreate", "[UAF][UAFChooser][unit][MustPass]")
{
	using namespace UE::UAF::Chooser;

	FUAFProxyPlayerNodeDesc Desc;
	CHECK(Desc.EvaluationFrequencyMode == EUAFChooserEvaluationFrequency::Auto);
	CHECK(Desc.GetResolvedEvaluationFrequency() == EUAFChooserEvaluationFrequency::OnCreate);

	Desc.EvaluationFrequencyMode = EUAFChooserEvaluationFrequency::OnUpdate;
	CHECK(Desc.GetResolvedEvaluationFrequency() == EUAFChooserEvaluationFrequency::OnUpdate);

	Desc.EvaluationFrequencyMode = EUAFChooserEvaluationFrequency::OnLoop;
	CHECK(Desc.GetResolvedEvaluationFrequency() == EUAFChooserEvaluationFrequency::OnLoop);
}

TEST_CASE("FUAFChooserPlayerNodeDesc.ConvertsLegacyEvaluationFrequency", "[UAF][UAFChooser][unit][MustPass]")
{
	using namespace UE::UAF::Chooser;

	CHECK(ConvertLegacyEvaluationFrequency(EChooserEvaluationFrequency::OnInitialUpdate) == EUAFChooserEvaluationFrequency::OnCreate);
	CHECK(ConvertLegacyEvaluationFrequency(EChooserEvaluationFrequency::OnBecomeRelevant) == EUAFChooserEvaluationFrequency::OnCreate);
	CHECK(ConvertLegacyEvaluationFrequency(EChooserEvaluationFrequency::OnLoop) == EUAFChooserEvaluationFrequency::OnLoop);
	CHECK(ConvertLegacyEvaluationFrequency(EChooserEvaluationFrequency::OnUpdate) == EUAFChooserEvaluationFrequency::OnUpdate);
}
