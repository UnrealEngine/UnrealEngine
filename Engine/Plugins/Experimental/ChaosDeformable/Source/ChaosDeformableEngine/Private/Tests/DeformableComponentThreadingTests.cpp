// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableComponent.h"
#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "Engine/EngineBaseTypes.h"
#include "Math/Rotator.h"
#include "Math/Vector.h"
#include "Tests/DeformableEngineTestUtils.h"

namespace UE::Chaos::Deformable::Private::ThreadingTests
{
	constexpr int32 NumStressFrames = 300;
	// Coprime periods so that the input changes land on different frame combinations
	constexpr int32 LODPeriod = 7;
	constexpr int32 TeleportPeriod = 11;
	constexpr int32 ReregisterPeriod = 13;
	constexpr int32 AssetSwapPeriod = 17;
	constexpr int32 TeleportAndResetPeriod = 23;

	/** Start the component's parallel step outside of the world tick, so that the game thread writes while the step runs. */
	void StartParallelStep(UDeformableComponent& Component)
	{
		UActorComponent& ActorComponent = Component;  // TickComponent is protected on the deformable component
		ActorComponent.TickComponent(EngineTestUtils::DeltaTime, LEVELTICK_All, &Component.PrimaryComponentTick);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableComponentThreadingStressTest, "ChaosDeformable.Component.Threading.Stress",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableComponentThreadingStressTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using namespace UE::Chaos::Deformable::Private::ThreadingTests;

	FDeformableTestSceneSettings Settings;
	Settings.bParallelSimulation = true;
	Settings.bAsyncInitialization = true;  // The proxy recreations below also race the initialization task
	FDeformableTestScene Scene(Settings);
	if (!Scene.CreateWorld(*this))
	{
		return false;
	}

	FClothGridParams SmallGrid;
	SmallGrid.NumPerSide = 3;
	UDeformableAsset* const TwoLODAsset = Scene.AddAsset(*this, { FClothGridParams() }, /*NumLODs =*/ 2);
	UDeformableAsset* const SmallAsset = Scene.AddAsset(*this, { SmallGrid });
	if (!TwoLODAsset || !SmallAsset)
	{
		return false;
	}
	UTEST_EQUAL(TEXT("Two LOD asset LOD count"), TwoLODAsset->GetLODNum(), 2);

	UDeformableComponent* const Swapping = Scene.AddComponent(*this, TwoLODAsset);
	UDeformableComponent* const Reregistering = Scene.AddComponent(*this, TwoLODAsset, FVector(500., 0., 0.));
	if (!Swapping || !Reregistering)
	{
		return false;
	}
	const TArray<UDeformableComponent*> Components = { Swapping, Reregistering };

	int32 NumMissingFrames = 0;
	int32 NumNonFiniteFrames = 0;
	bool bReportedFailure = false;
	for (int32 Frame = 0; Frame < NumStressFrames; ++Frame)
	{
		// Races game-thread input writes (transform, LOD, teleport, asset swap, re-register) against the parallel step reading the proxy input buffer (UE-395683 class)
		for (UDeformableComponent* const Component : Components)
		{
			if (Component->IsRegistered())
			{
				StartParallelStep(*Component);
			}
		}

		const double Angle = (double)Frame * 0.1;
		for (int32 ComponentIndex = 0; ComponentIndex < Components.Num(); ++ComponentIndex)
		{
			UDeformableComponent* const Component = Components[ComponentIndex];
			const FVector Location((double)ComponentIndex * 500. + 100. * FMath::Sin(Angle), 100. * FMath::Cos(Angle), 20. * FMath::Sin(3. * Angle));
			Component->SetWorldLocationAndRotation(Location, FRotator(0., FMath::Fmod((double)Frame * 7., 360.), 0.));
			Component->SetForcedLOD((Frame / LODPeriod) % 3);  // Automatic, then LOD 0 and 1, clamped on the one LOD asset
			if (Frame % TeleportAndResetPeriod == 0)
			{
				Component->ForceNextUpdateTeleportAndReset();
			}
			else if (Frame % TeleportPeriod == 0)
			{
				Component->ForceNextUpdateTeleport();
			}
		}
		if (Frame % AssetSwapPeriod == AssetSwapPeriod - 1)
		{
			// Through SetSkinnedAssetAndUpdate, which recreates the proxy
			Swapping->SetAsset(Swapping->GetAsset() == TwoLODAsset ? SmallAsset : TwoLODAsset);
		}
		if (Frame % ReregisterPeriod == ReregisterPeriod - 1)
		{
			Reregistering->UnregisterComponent();
			Reregistering->RegisterComponentWithWorld(Scene.GetWorld());
		}

		Scene.Tick(1);

		for (const UDeformableComponent* const Component : Components)
		{
			const TArray<FVector3f> Positions = GetDeformablePositions(*Component);
			const bool bHasFrameData = !Positions.IsEmpty();
			const bool bIsFinite = ArePositionsFinite(Positions);
			NumMissingFrames += bHasFrameData ? 0 : 1;
			NumNonFiniteFrames += bIsFinite ? 0 : 1;
			if ((!bHasFrameData || !bIsFinite) && !bReportedFailure)
			{
				bReportedFailure = true;
				AddInfo(FString::Printf(TEXT("First failure at frame %d on %s: %d positions, finite %d, proxy %d"),
					Frame, *Component->GetName(), Positions.Num(), bIsFinite, Component->GetDeformableSimulationProxy() != nullptr));
			}
		}
	}

	const int32 NumComponentFrames = NumStressFrames * Components.Num();
	TestEqual(FString::Printf(TEXT("Component frames without simulation data (of %d)"), NumComponentFrames), NumMissingFrames, 0);
	TestEqual(FString::Printf(TEXT("Component frames with non-finite positions (of %d)"), NumComponentFrames), NumNonFiniteFrames, 0);
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
