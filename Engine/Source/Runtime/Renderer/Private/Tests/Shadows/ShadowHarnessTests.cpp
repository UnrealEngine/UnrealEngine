// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "LightSceneInfo.h"
#include "Misc/AutomationTest.h"
#include "PrimitiveOctreeExtension.h"
#include "PrimitiveSceneInfo.h"
#include "ScenePrivate.h"
#include "SceneCore.h"
#include "Tests/Shadows/ShadowTestScene.h"

namespace UE::Shadow::Test
{
	/**
	 * Compares every light's interactions with the full evaluation of every (light, primitive) pair, AffectsPrimitive + ShouldCreate:
	 * the reference the caster grid must match. Returns the number of pairs that should interact, so a table that tests nothing shows.
	 */
	static int32 CheckInteractionsMatchFullEvaluation(FAutomationTestBase& Test, const TCHAR* Stage, FShadowTestScene& TestScene,
		TConstArrayView<ULightComponent*> Lights, TConstArrayView<UStaticMeshComponent*> Primitives)
	{
		FScene& Scene = TestScene.GetScene();
		int32 NumInteracting = 0;
		TSet<const FPrimitiveSceneInfo*> Interacting;
		for (const ULightComponent* Light : Lights)
		{
			FLightSceneInfo* LightSceneInfo = TestScene.FindLightSceneInfo(*Light);
			if (!LightSceneInfo)
			{
				Test.AddError(FString::Printf(TEXT("%s: %s has no light scene info (render state %d, proxy %d, affects world %d, visible %d)."), Stage, *Light->GetName(),
					Light->IsRenderStateCreated(), Light->SceneProxy != nullptr, Light->bAffectsWorld, Light->ShouldRender()));
				continue;
			}

			Interacting.Reset();
			for (const FLightPrimitiveInteraction* List : { LightSceneInfo->GetDynamicInteractionOftenMovingPrimitiveList(), LightSceneInfo->GetDynamicInteractionStaticPrimitiveList() })
			{
				for (const FLightPrimitiveInteraction* Interaction = List; Interaction; Interaction = Interaction->GetNextPrimitive())
				{
					Interacting.Add(Interaction->GetPrimitiveSceneInfo());
				}
			}

			const FLightSceneInfoCompact LightCompact(LightSceneInfo);
			for (const UStaticMeshComponent* Primitive : Primitives)
			{
				const FPrimitiveSceneInfo* PrimitiveSceneInfo = TestScene.FindPrimitiveSceneInfo(*Primitive);
				if (!PrimitiveSceneInfo)
				{
					Test.AddError(FString::Printf(TEXT("%s: %s is not in the scene."), Stage, *Primitive->GetName()));
					continue;
				}

				const FPrimitiveSceneInfoCompact PrimitiveCompact(Scene.PrimitiveData, PrimitiveSceneInfo->GetSceneDataId());
				const bool bExpected = LightSceneInfo->ShouldCreateLightPrimitiveInteraction(LightCompact, PrimitiveCompact);
				// zach-lint: allow lookup-in-loop reference check over a handful of pairs
				const bool bActual = Interacting.Contains(PrimitiveSceneInfo);
				NumInteracting += bExpected ? 1 : 0;
				if (bExpected != bActual)
				{
					Test.AddError(FString::Printf(TEXT("%s: %s and %s have %s interaction, but the full evaluation says they %s."), Stage, *Light->GetName(), *Primitive->GetName(),
						bActual ? TEXT("an") : TEXT("no"), bExpected ? TEXT("interact") : TEXT("do not")));
				}
			}
		}
		return NumInteracting;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShadowHarnessInteractionsTest,
	"System.Renderer.Shadow.Harness.InteractionsMatchFullEvaluation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FShadowHarnessInteractionsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Shadow::Test;

	FShadowTestScene TestScene;
	if (!TestTrue(TEXT("Engine cube is available"), TestScene.IsValid()))
	{
		return false;
	}

	// A row of casters along X with mixed mobility and channels; the local lights reach part of the row, so pairs fall on both sides.
	constexpr int32 NumPrimitives = 8;
	TArray<UStaticMeshComponent*> Primitives;
	Primitives.Reserve(NumPrimitives);
	for (int32 Index = 0; Index < NumPrimitives; ++Index)
	{
		const EComponentMobility::Type Mobility = (Index % 2) ? EComponentMobility::Movable : EComponentMobility::Stationary;
		Primitives.Add(TestScene.AddPrimitive(FTransform(FVector(Index * 400.0, 0.0, 50.0)), Mobility));
	}
	// Lighting channel 1 only: no light below uses it, so it pairs with nothing despite being in range.
	const bool bChannel0 = false;
	const bool bChannel1 = true;
	const bool bChannel2 = false;
	Primitives[1]->SetLightingChannels(bChannel0, bChannel1, bChannel2);

	TArray<ULightComponent*> Lights;
	ULightComponent* Point = TestScene.AddLight<UPointLightComponent>(FTransform(FVector(0.0, 0.0, 300.0)), EComponentMobility::Movable,
		[](UPointLightComponent& Light) { Light.AttenuationRadius = 900.0f; });
	Lights.Add(Point);
	Lights.Add(TestScene.AddLight<USpotLightComponent>(FTransform(FRotator(-90.0, 0.0, 0.0), FVector(1600.0, 0.0, 500.0)), EComponentMobility::Stationary,
		[](USpotLightComponent& Light) { Light.AttenuationRadius = 800.0f; Light.OuterConeAngle = 30.0f; }));
	Lights.Add(TestScene.AddLight<URectLightComponent>(FTransform(FRotator(-90.0, 0.0, 0.0), FVector(2800.0, 0.0, 400.0)), EComponentMobility::Movable,
		[](URectLightComponent& Light) { Light.AttenuationRadius = 700.0f; }));
	// Stationary directional: interacts with every lit primitive. A movable one only keeps per-object interactions.
	Lights.Add(TestScene.AddLight<UDirectionalLightComponent>(FTransform(FRotator(-45.0, 30.0, 0.0)), EComponentMobility::Stationary,
		[](UDirectionalLightComponent&) {}));
	Lights.Add(TestScene.AddLight<UDirectionalLightComponent>(FTransform(FRotator(-60.0, 120.0, 0.0)), EComponentMobility::Movable,
		[](UDirectionalLightComponent&) {}));
	for (const ULightComponent* Light : Lights)
	{
		// Without static shadowing the stationary directional light creates no interactions, and the check below would agree vacuously.
		TestEqual(FString::Printf(TEXT("%s has static shadowing exactly when it is not movable"), *Light->GetName()), Light->HasStaticShadowing(),
			Light->Mobility != EComponentMobility::Movable);
	}

	TestScene.Flush();
	const int32 NumAfterAdd = CheckInteractionsMatchFullEvaluation(*this, TEXT("After add"), TestScene, Lights, Primitives);
	TestTrue(TEXT("Some pairs interact and some do not"), NumAfterAdd > 0 && NumAfterAdd < Lights.Num() * Primitives.Num());

	// A light move re-evaluates its pairs: the point light leaves the first casters and reaches the far end of the row.
	Point->SetWorldLocation(FVector(2400.0, 0.0, 300.0));
	TestScene.Flush();
	CheckInteractionsMatchFullEvaluation(*this, TEXT("After light move"), TestScene, Lights, Primitives);

	// A primitive move re-evaluates its pairs.
	Primitives[3]->SetWorldLocation(FVector(1600.0, 0.0, 50.0));
	TestScene.Flush();
	CheckInteractionsMatchFullEvaluation(*this, TEXT("After primitive move"), TestScene, Lights, Primitives);

	// A light radius change re-evaluates its pairs.
	CastChecked<UPointLightComponent>(Point)->SetAttenuationRadius(200.0f);
	TestScene.Flush();
	CheckInteractionsMatchFullEvaluation(*this, TEXT("After radius change"), TestScene, Lights, Primitives);

	return !HasAnyErrors();
}

#endif // WITH_DEV_AUTOMATION_TESTS
