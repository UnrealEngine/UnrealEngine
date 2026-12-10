// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableComponent.h"
#include "ChaosDeformable/DeformableComponentAdapter.h"
#include "ChaosDeformable/DeformableSimulationProxy.h"
#include "ClothingSystemRuntimeTypes.h"
#include "Components/SkinnedMeshComponent.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "GameFramework/Actor.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "Tests/DeformableEngineTestUtils.h"

// Each deformable component owns its proxy and solver: the solver is shared by the assets of one component (IDeformableComponentAdapter::GetAssets),
// and the only cross-component link is a follower displaying its leader's simulation (bBindToLeaderComponent). These tests cover those configurations.
namespace UE::Chaos::Deformable::Private::MultiComponentTests
{
	// Free fall adds about g * dt^2 = 1.1 cm per frame to the step, a reset or a skipped or doubled step changes it by tens of cm
	constexpr float StepJumpTolerance = 5.f;

	float GetCentroidZ(const UDeformableComponent& Component)
	{
		return EngineTestUtils::GetPositionsCentroid(EngineTestUtils::GetDeformablePositions(Component)).Z;
	}

	/** Unregister Other, and check that Component's next step continues the fall of the previous one. */
	bool TestUnregisterKeepsSimulating(FAutomationTestBase& Test, EngineTestUtils::FDeformableTestScene& Scene, const UDeformableComponent& Component, UDeformableComponent& Other)
	{
		const float Z0 = GetCentroidZ(Component);
		Scene.Tick(1);
		const float Z1 = GetCentroidZ(Component);
		Other.UnregisterComponent();
		Test.TestNull(TEXT("Unregistered component released its proxy"), Other.GetDeformableSimulationProxy());
		Scene.Tick(1);
		const TArray<FVector3f> Positions = EngineTestUtils::GetDeformablePositions(Component);
		if (!Test.TestEqual(TEXT("Particle count after the other component unregistered"), Positions.Num(), EngineTestUtils::NumParticles)
			|| !Test.TestTrue(TEXT("Positions are finite after the other component unregistered"), EngineTestUtils::ArePositionsFinite(Positions)))
		{
			return false;
		}
		const float StepBefore = Z1 - Z0;
		const float StepAfter = EngineTestUtils::GetPositionsCentroid(Positions).Z - Z1;
		return Test.TestTrue(FString::Printf(TEXT("No jump when the other component unregisters (step %.2f cm before, %.2f cm after, tolerance %.1f cm)"), StepBefore, StepAfter, StepJumpTolerance),
				FMath::Abs(StepAfter - StepBefore) < StepJumpTolerance)
			&& Test.TestTrue(FString::Printf(TEXT("Keeps falling after the other component unregisters (step %.2f cm)"), StepAfter), StepAfter < 0.f);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableComponentTwoActorsShareAssetTest, "ChaosDeformable.Component.MultiComponent.TwoActorsSharingAnAssetSimulateIndependently",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableComponentTwoActorsShareAssetTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using namespace UE::Chaos::Deformable::Private::MultiComponentTests;
	using UE::Chaos::Deformable::FDeformableSimulationProxy;
	using UE::Chaos::Deformable::IDeformableComponentAdapter;

	FDeformableTestScene Scene;
	if (!Scene.CreateWorld(*this))
	{
		return false;
	}
	UDeformableAsset* const Asset = Scene.AddAsset(*this, { FClothGridParams() });
	UDeformableComponent* const First = Asset ? Scene.AddComponent(*this, Asset, FVector::ZeroVector, /*bWithOwnerActor =*/ true) : nullptr;
	UDeformableComponent* const Second = Asset ? Scene.AddComponent(*this, Asset, FVector(1000., 0., 0.), /*bWithOwnerActor =*/ true) : nullptr;
	if (!First || !Second)
	{
		return false;
	}
	TestTrue(TEXT("Components are on distinct actors"), First->GetOwner() && Second->GetOwner() && First->GetOwner() != Second->GetOwner());
	TestTrue(TEXT("Both components use the shared asset as solver config"), First->GetSolverConfigAsset() == Asset && Second->GetSolverConfigAsset() == Asset);

	const FDeformableSimulationProxy* const FirstProxy = First->GetDeformableSimulationProxy();
	const FDeformableSimulationProxy* const SecondProxy = Second->GetDeformableSimulationProxy();
	TestTrue(TEXT("Each component owns its solver"), FirstProxy->GetSolver() && SecondProxy->GetSolver() && FirstProxy->GetSolver() != SecondProxy->GetSolver());

	const IDeformableComponentAdapter& FirstAdapter = *First;
	const IDeformableComponentAdapter& SecondAdapter = *Second;
	const int32 FirstGroupId = FirstAdapter.GetSimulationGroupId(Asset, 0);
	const int32 SecondGroupId = SecondAdapter.GetSimulationGroupId(Asset, 0);
	TestTrue(FString::Printf(TEXT("Both components bind the asset model (group ids %d and %d)"), FirstGroupId, SecondGroupId), FirstGroupId != INDEX_NONE && SecondGroupId != INDEX_NONE);
	AddInfo(FString::Printf(TEXT("Group ids are model indices local to each solver (%d and %d), distinct ids in one solver are covered by TwoPiecesShareOneSolver"), FirstGroupId, SecondGroupId));

	Scene.Tick(15);
	const float FirstZ = GetCentroidZ(*First);
	const float SecondZ = GetCentroidZ(*Second);
	TestTrue(FString::Printf(TEXT("First component falls (centroid z %.1f cm, expected < -50 cm)"), FirstZ), FirstZ < -50.f);
	TestTrue(FString::Printf(TEXT("Second component falls (centroid z %.1f cm, expected < -50 cm)"), SecondZ), SecondZ < -50.f);
	// Positions are component relative, so identical solvers in different places give the same results
	AddInfo(FString::Printf(TEXT("Max distance between the two simulations: %g cm"), GetMaxPositionDistance(GetDeformablePositions(*First), GetDeformablePositions(*Second))));

	TestUnregisterKeepsSimulating(*this, Scene, *First, *Second);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableComponentTwoPiecesShareOneSolverTest, "ChaosDeformable.Component.MultiComponent.TwoPiecesShareOneSolver",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableComponentTwoPiecesShareOneSolverTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using UE::Chaos::Deformable::FDeformableSimulationProxy;
	using UE::Chaos::Deformable::IDeformableComponentAdapter;

	FDeformableTestScene Scene;
	if (!Scene.CreateWorld(*this))
	{
		return false;
	}
	constexpr float PieceSeparation = 200.f;
	FClothGridParams SecondPiece;
	SecondPiece.Origin = FVector3f(PieceSeparation, 0.f, 0.f);
	UDeformableAsset* const Asset = Scene.AddAsset(*this, { FClothGridParams(), SecondPiece });
	if (!Asset)
	{
		return false;
	}
	UTEST_EQUAL(TEXT("One simulation model per piece"), Asset->GetNumSimulationModels(), 2);
	UDeformableComponent* const Component = Scene.AddComponent(*this, Asset);
	if (!Component)
	{
		return false;
	}
	const FDeformableSimulationProxy* const Proxy = Component->GetDeformableSimulationProxy();
	UTEST_EQUAL(TEXT("Both pieces simulate in the component's solver"), Proxy->GetNumDeformables(), 2);
	TestTrue(TEXT("The asset is the solver config"), Component->GetSolverConfigAsset() == Asset);

	const IDeformableComponentAdapter& Adapter = *Component;
	const int32 FirstGroupId = Adapter.GetSimulationGroupId(Asset, 0);
	const int32 SecondGroupId = Adapter.GetSimulationGroupId(Asset, 1);
	UTEST_TRUE(FString::Printf(TEXT("Distinct group ids in the shared solver (%d and %d)"), FirstGroupId, SecondGroupId),
		FirstGroupId != INDEX_NONE && SecondGroupId != INDEX_NONE && FirstGroupId != SecondGroupId);

	Scene.Tick(15);
	UTEST_EQUAL(TEXT("Simulation data per group"), Proxy->GetCurrentSimulationData_AnyThread().Num(), 2);
	const TArray<FVector3f> FirstPositions = GetDeformablePositions(*Component, FirstGroupId);
	const TArray<FVector3f> SecondPositions = GetDeformablePositions(*Component, SecondGroupId);
	UTEST_EQUAL(TEXT("First piece particle count"), FirstPositions.Num(), NumParticles);
	UTEST_EQUAL(TEXT("Second piece particle count"), SecondPositions.Num(), NumParticles);
	UTEST_TRUE(TEXT("Positions are finite"), ArePositionsFinite(FirstPositions) && ArePositionsFinite(SecondPositions));

	const FVector3f FirstCentroid = GetPositionsCentroid(FirstPositions);
	const FVector3f SecondCentroid = GetPositionsCentroid(SecondPositions);
	TestTrue(FString::Printf(TEXT("First piece falls (centroid z %.1f cm, expected < -50 cm)"), FirstCentroid.Z), FirstCentroid.Z < -50.f);
	TestTrue(FString::Printf(TEXT("Second piece falls (centroid z %.1f cm, expected < -50 cm)"), SecondCentroid.Z), SecondCentroid.Z < -50.f);
	// The pieces don't interact, so the build separation holds while they fall (a shared or swapped particle range would collapse it)
	const float Separation = FMath::Abs(SecondCentroid.X - FirstCentroid.X);
	TestTrue(FString::Printf(TEXT("Pieces keep their separation (%.1f cm, built %.0f cm apart, tolerance 20 cm)"), Separation, PieceSeparation), FMath::Abs(Separation - PieceSeparation) < 20.f);

	// The override map is how a host shares one map between several proxies: only this proxy's groups are written
	constexpr int32 ForeignGroupId = 99;
	TMap<int32, FClothSimulData> OverrideMap;
	OverrideMap.Add(ForeignGroupId, FClothSimulData());
	GetMutableDeformableProxy(*Component)->PostSimulate_GameThread(&OverrideMap);
	TestTrue(TEXT("Override map receives both groups"), OverrideMap.Contains(FirstGroupId) && OverrideMap.Contains(SecondGroupId));
	TestTrue(TEXT("Override map keeps the foreign group"), OverrideMap.Contains(ForeignGroupId));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableComponentFollowerBindsToLeaderTest, "ChaosDeformable.Component.MultiComponent.FollowerBindsToLeaderSimulation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableComponentFollowerBindsToLeaderTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using namespace UE::Chaos::Deformable::Private::MultiComponentTests;

	FDeformableTestScene Scene;
	if (!Scene.CreateWorld(*this))
	{
		return false;
	}
	UDeformableAsset* const Asset = Scene.AddAsset(*this, { FClothGridParams() });
	UDeformableComponent* const Leader = Asset ? Scene.AddComponent(*this, Asset, FVector::ZeroVector, /*bWithOwnerActor =*/ true) : nullptr;
	UDeformableComponent* const Follower = Leader ? Scene.AddAttachedComponent(*this, Asset, *Leader, /*bBindToLeaderComponent =*/ true) : nullptr;
	if (!Follower)
	{
		return false;
	}
	TestTrue(TEXT("Follower uses the leader pose"), Follower->LeaderPoseComponent.Get() == Leader);
	TestTrue(TEXT("Follower binds to the leader simulation"), Follower->GetBindToLeaderComponent());

	Scene.Tick(15);
	const float LeaderZ = GetCentroidZ(*Leader);
	TestTrue(FString::Printf(TEXT("Leader falls (centroid z %.1f cm, expected < -50 cm)"), LeaderZ), LeaderZ < -50.f);

	TMap<int32, FClothSimulData> FollowerData;
	FMatrix FollowerLocalToWorld;
	float FollowerBlendWeight = 0.f;
	const USkinnedMeshComponent& FollowerMesh = *Follower;
	FollowerMesh.GetUpdateClothSimulationData_AnyThread(FollowerData, FollowerLocalToWorld, FollowerBlendWeight);
	const FClothSimulData* const FollowerGroupData = FollowerData.Find(0);
	UTEST_NOT_NULL(TEXT("Follower reads simulation data"), FollowerGroupData);
	// The follower's data is a copy of the leader's map
	const float LeaderDistance = GetMaxPositionDistance(TArray<FVector3f>(FollowerGroupData->Positions), GetDeformablePositions(*Leader));
	TestTrue(FString::Printf(TEXT("Follower shows the leader simulation (max distance %g cm, expected 0)"), LeaderDistance), LeaderDistance <= 1.e-4f);
	TestTrue(FString::Printf(TEXT("Follower blends the simulation in (weight %g)"), FollowerBlendWeight), FollowerBlendWeight > 0.f);
	AddInfo(FString::Printf(TEXT("Bound follower still owns a stepping proxy: %s"), Follower->GetDeformableSimulationProxy() ? TEXT("yes") : TEXT("no")));

	TestUnregisterKeepsSimulating(*this, Scene, *Leader, *Follower);
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
