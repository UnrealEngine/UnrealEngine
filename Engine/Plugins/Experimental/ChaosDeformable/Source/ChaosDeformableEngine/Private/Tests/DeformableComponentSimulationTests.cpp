// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ChaosDeformable/DeformableComponent.h"
#include "Math/Vector.h"
#include "Tests/DeformableEngineTestUtils.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableComponentFallsUnderGravityTest, "ChaosDeformable.Component.Simulation.FallsUnderGravity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableComponentFallsUnderGravityTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;

	FDeformableTestScene Scene;
	if (!Scene.Initialize(*this))
	{
		return false;
	}

	Scene.Tick(1);
	const TArray<FVector3f> StartPositions = Scene.GetPositions();
	UTEST_EQUAL(TEXT("Particle count after the first tick"), StartPositions.Num(), NumParticles);
	UTEST_TRUE(TEXT("Start positions are finite"), ArePositionsFinite(StartPositions));
	UTEST_TRUE(TEXT("First frame starts from the start pose"), FMath::Abs(GetPositionsCentroid(StartPositions).Z) < 5.f);

	Scene.Tick(29);
	const TArray<FVector3f> Positions = Scene.GetPositions();
	UTEST_EQUAL(TEXT("Particle count"), Positions.Num(), NumParticles);
	UTEST_TRUE(TEXT("Positions are finite"), ArePositionsFinite(Positions));
	UTEST_TRUE(TEXT("Cloth fell under gravity"), GetPositionsCentroid(Positions).Z < -100.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableComponentTeleportAndResetTest, "ChaosDeformable.Component.Teleport.TeleportAndResetRestoresStartPose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableComponentTeleportAndResetTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;

	FDeformableTestScene Scene;
	if (!Scene.Initialize(*this))
	{
		return false;
	}

	Scene.Tick(30);
	UTEST_TRUE(TEXT("Cloth fell before the reset"), Scene.GetCentroid().Z < -100.f);

	Scene.GetComponent().ForceNextUpdateTeleportAndReset();
	Scene.Tick(1);
	const TArray<FVector3f> Positions = Scene.GetPositions();
	UTEST_EQUAL(TEXT("Particle count"), Positions.Num(), NumParticles);
	// One step of gravity after the reset
	for (int32 Index = 0; Index < Positions.Num(); ++Index)
	{
		TestTrue(FString::Printf(TEXT("Particle %d back at its start pose"), Index), (Positions[Index] - GetGridStartPosition(Index)).Size() < 5.f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableComponentTeleportKeepsPoseTest, "ChaosDeformable.Component.Teleport.TeleportKeepsPose",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableComponentTeleportKeepsPoseTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;

	FDeformableTestScene Scene;
	if (!Scene.Initialize(*this))
	{
		return false;
	}

	Scene.Tick(15);
	const FVector3f Before = Scene.GetCentroid();
	UTEST_TRUE(TEXT("Cloth fell before the teleport"), Before.Z < -50.f);

	// Clear the default bReset so the forced teleport doesn't reset, see ForceNextUpdateTeleportResetsWithDefaultReset
	Scene.GetComponent().ResetTeleportMode();
	Scene.GetComponent().SetWorldLocation(FVector(10000., 0., 0.));
	Scene.GetComponent().ForceNextUpdateTeleport();
	Scene.Tick(1);
	const TArray<FVector3f> Positions = Scene.GetPositions();
	UTEST_EQUAL(TEXT("Particle count"), Positions.Num(), NumParticles);
	UTEST_TRUE(TEXT("Positions are finite"), ArePositionsFinite(Positions));
	const FVector3f After = GetPositionsCentroid(Positions);
	// Positions are reference-bone relative, so a teleported cloth stays put relative to the component and keeps falling
	UTEST_TRUE(TEXT("Teleport keeps X"), FMath::Abs(After.X - Before.X) < 1.f);
	UTEST_TRUE(TEXT("Teleport keeps Y"), FMath::Abs(After.Y - Before.Y) < 1.f);
	UTEST_TRUE(TEXT("Teleport keeps falling"), After.Z < Before.Z);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableComponentForceTeleportDefaultResetTest, "ChaosDeformable.Component.Teleport.ForceNextUpdateTeleportResetsWithDefaultReset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableComponentForceTeleportDefaultResetTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;

	FDeformableTestScene Scene;
	if (!Scene.Initialize(*this))
	{
		return false;
	}

	Scene.Tick(15);
	const FVector3f Before = Scene.GetCentroid();
	UTEST_TRUE(TEXT("Cloth fell before the teleport"), Before.Z < -50.f);

	// Same as UChaosClothComponent: bReset defaults to 1, so a forced teleport also resets the pose unless ResetTeleportMode is called
	Scene.GetComponent().ForceNextUpdateTeleport();
	Scene.Tick(1);
	UTEST_TRUE(TEXT("Forced teleport with the default bReset resets the fallen pose"), Scene.GetCentroid().Z > 0.5f * Before.Z);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableComponentReregisterTest, "ChaosDeformable.Component.Simulation.ReregisterKeepsSimulating",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableComponentReregisterTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;

	FDeformableTestScene Scene;
	if (!Scene.Initialize(*this))
	{
		return false;
	}

	Scene.Tick(5);
	Scene.GetComponent().UnregisterComponent();
	UTEST_NULL(TEXT("Proxy released on unregister"), Scene.GetComponent().GetDeformableSimulationProxy());

	Scene.GetComponent().RegisterComponentWithWorld(Scene.GetWorld());
	UTEST_NOT_NULL(TEXT("Proxy recreated on register"), Scene.GetComponent().GetDeformableSimulationProxy());
	Scene.Tick(5);
	const TArray<FVector3f> Positions = Scene.GetPositions();
	UTEST_EQUAL(TEXT("Particle count"), Positions.Num(), NumParticles);
	UTEST_TRUE(TEXT("Positions are finite"), ArePositionsFinite(Positions));
	UTEST_TRUE(TEXT("Cloth falls after re-registering"), GetPositionsCentroid(Positions).Z < 0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableComponentAsyncInitializationNoWaitTest, "ChaosDeformable.Component.Simulation.AsyncInitializationWithoutWaitStartsLater",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableComponentAsyncInitializationNoWaitTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;

	const FScopedCVar EnableAsync(TEXT("p.ChaosDeformableAsset.EnableAsyncClothInitialization"), TEXT("1"));
	const FScopedCVar NoWait(TEXT("p.ChaosDeformableAsset.WaitForAsyncClothInitialization"), TEXT("0"));

	FDeformableTestScene Scene;
	if (!Scene.Initialize(*this))
	{
		return false;
	}

	// Ticks and bounds queries while the initialization task runs must not touch the solver; the simulation starts once it completes
	constexpr int32 MaxTicks = 120;
	for (int32 TickIndex = 0; TickIndex < MaxTicks && Scene.GetCentroid().Z > -100.f; ++TickIndex)
	{
		Scene.Tick(1);
		Scene.GetComponent().UpdateBounds();
	}
	const TArray<FVector3f> Positions = Scene.GetPositions();
	UTEST_EQUAL(TEXT("Particle count"), Positions.Num(), NumParticles);
	UTEST_TRUE(TEXT("Positions are finite"), ArePositionsFinite(Positions));
	UTEST_TRUE(TEXT("Cloth fell once the asynchronous initialization completed"), GetPositionsCentroid(Positions).Z < -100.f);
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
