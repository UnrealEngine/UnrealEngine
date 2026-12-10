// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Components/DecalComponent.h"
#include "Engine/World.h"
#include "FastGeoDecalComponent.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "MaterialDomain.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

namespace UE::FastGeoDecalBatchingTests
{
	struct FDecalSpec
	{
		FVector Location = FVector::ZeroVector;
		FVector Scale = FVector::OneVector;
		UMaterialInterface* Material = nullptr;
		int32 SortOrder = 0;
		FLinearColor Color = FLinearColor::White;
		float FadeDuration = 0.0f;
		float FadeInDuration = 0.0f;
		bool bVisible = true;
		bool bHiddenInGame = false;
		bool bOwnerNoSee = false;
		bool bOnlyOwnerSee = false;
		bool bDestroyOwnerAfterFade = false;
		EDetailMode DetailMode = DM_Low;
	};

	/**
	 * FastGeo decals as the cell transformer builds them, from transient decal components: a decal that can share a
	 * primitive merges into the first earlier decal that takes it. OutComponentPerSpec has the decal component of each spec.
	 */
	static TArray<FFastGeoDecalComponent> MakeDecals(UWorld* InWorld, TConstArrayView<FDecalSpec> InSpecs, TArray<int32>* OutComponentPerSpec = nullptr)
	{
		TArray<FFastGeoDecalComponent> Decals;
		for (FDecalSpec const& Spec : InSpecs)
		{
			// Outer in a world: the fade setters arm the lifespan timer.
			UDecalComponent* Component = NewObject<UDecalComponent>(InWorld);
			Component->DecalSize = FVector(64.0f, 128.0f, 128.0f);
			Component->SetDecalMaterial(Spec.Material);
			Component->SortOrder = Spec.SortOrder;
			Component->DecalColor = Spec.Color;
			Component->SetFadeOut(0.0f, Spec.FadeDuration, false);
			Component->SetFadeIn(0.0f, Spec.FadeInDuration);
			Component->SetVisibleFlag(Spec.bVisible);
			Component->bHiddenInGame = Spec.bHiddenInGame;
			Component->bOwnerNoSee = Spec.bOwnerNoSee;
			Component->bOnlyOwnerSee = Spec.bOnlyOwnerSee;
			Component->bDestroyOwnerAfterFade = Spec.bDestroyOwnerAfterFade;
			Component->DetailMode = Spec.DetailMode;
			Component->SetWorldTransform(FTransform(FRotator::ZeroRotator, Spec.Location, Spec.Scale));

			FFastGeoDecalComponent Decal(Decals.Num());
			Decal.InitializeFromComponent(Component);
			int32 ComponentIndex = INDEX_NONE;
			for (int32 ExistingIndex = 0; ExistingIndex < Decals.Num() && ComponentIndex == INDEX_NONE; ++ExistingIndex)
			{
				if (Decals[ExistingIndex].TryMerge(Decal))
				{
					ComponentIndex = ExistingIndex;
				}
			}
			if (ComponentIndex == INDEX_NONE)
			{
				ComponentIndex = Decals.Emplace(Decal);
			}
			if (OutComponentPerSpec)
			{
				OutComponentPerSpec->Add(ComponentIndex);
			}
		}
		return Decals;
	}
}

/**
 * Which FastGeo decals of one cell merge into one decal component when the cell is built: same material, sort order, visibility flags, handedness and
 * detail mode share, any other value may differ. Lifespan, destroy-after-fade and owner-see decals stay single.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFastGeoDecalBatchingGroupingTest, "System.FastGeo.Decals.Batching.GroupingKey", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::EditorContext)
bool FFastGeoDecalBatchingGroupingTest::RunTest(const FString& Parameters)
{
	using namespace UE::FastGeoDecalBatchingTests;

	IConsoleVariable* BatchingCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("FastGeo.Decal.Batching"));
	UTEST_NOT_NULL(TEXT("FastGeo.Decal.Batching exists"), BatchingCVar);
	const int32 PreviousBatching = BatchingCVar->GetInt();
	BatchingCVar->Set(1, ECVF_SetByCode);

	UMaterialInterface* MaterialA = UMaterial::GetDefaultMaterial(MD_DeferredDecal);
	UMaterial* MaterialB = NewObject<UMaterial>(GetTransientPackage());
	MaterialB->MaterialDomain = MD_DeferredDecal;

	TArray<FDecalSpec> Specs;
	// 0..3: one batch. Location, uniform and non-uniform scale, colour differ.
	Specs.Add({ .Location = FVector(0, 0, 0), .Material = MaterialA });
	Specs.Add({ .Location = FVector(500, 0, 0), .Material = MaterialA, .Color = FLinearColor::Red });
	Specs.Add({ .Location = FVector(0, 500, 0), .Scale = FVector(2, 1, 3), .Material = MaterialA });
	Specs.Add({ .Location = FVector(800, 800, 0), .Material = MaterialA, .FadeInDuration = 2.0f });
	// 4, 5: other material, one batch.
	Specs.Add({ .Location = FVector(0, 0, 100), .Material = MaterialB });
	Specs.Add({ .Location = FVector(0, 100, 100), .Material = MaterialB });
	// 6, 7: other sort order, one batch.
	Specs.Add({ .Material = MaterialA, .SortOrder = 3 });
	Specs.Add({ .Location = FVector(10, 0, 0), .Material = MaterialA, .SortOrder = 3 });
	// 8, 9: hidden in game (draw in editor only), one batch.
	Specs.Add({ .Material = MaterialA, .bHiddenInGame = true });
	Specs.Add({ .Location = FVector(20, 0, 0), .Material = MaterialA, .bHiddenInGame = true });
	// 10, 11: mirrored, one batch apart from the others.
	Specs.Add({ .Scale = FVector(-1, 1, 1), .Material = MaterialA });
	Specs.Add({ .Location = FVector(30, 0, 0), .Scale = FVector(1, -1, 1), .Material = MaterialA });
	// 12, 14, 15: addressed individually (lifespan, owner-see), single primitives.
	Specs.Add({ .Material = MaterialA, .FadeDuration = 1.0f });
	// 13: destroy-after-fade without a fade out (the UDecalComponent default) does nothing, batches with 0.
	Specs.Add({ .Location = FVector(40, 0, 0), .Material = MaterialA, .bDestroyOwnerAfterFade = true });
	Specs.Add({ .Material = MaterialA, .bOwnerNoSee = true });
	Specs.Add({ .Material = MaterialA, .bOnlyOwnerSee = true });
	// 16: the only decal of its key, single.
	Specs.Add({ .Material = MaterialA, .SortOrder = 7 });
	// 17, 18: another detail mode, one batch apart from batch 0. The batch draws by its leader's detail mode, so a
	// batch must not mix detail modes.
	Specs.Add({ .Location = FVector(50, 0, 0), .Material = MaterialA, .DetailMode = DM_Epic });
	Specs.Add({ .Location = FVector(60, 0, 0), .Material = MaterialA, .DetailMode = DM_Epic });

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, TEXT("FastGeoDecalBatchingTestWorld"));
	UTEST_NOT_NULL(TEXT("World"), World);
	TArray<int32> ComponentPerSpec;
	TArray<FFastGeoDecalComponent> Decals = MakeDecals(World, Specs, &ComponentPerSpec);

	const TArray<int32> ExpectedComponentPerSpec = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 0, 6, 7, 8, 9, 9 };
	TestTrue(TEXT("Decal component per decal"), ComponentPerSpec == ExpectedComponentPerSpec);
	if (TestEqual(TEXT("Decal components"), Decals.Num(), 10))
	{
		TestEqual(TEXT("Component 0 draws 5 decals"), Decals[0].GetNumBatchedDecals(), 5);
		TestEqual(TEXT("Component 1 draws 2 decals"), Decals[1].GetNumBatchedDecals(), 2);
		TestEqual(TEXT("A fade out decal draws itself"), Decals[5].GetNumBatchedDecals(), 1);
		TestTrue(TEXT("Fade out decals do not batch"), !Decals[5].CanBatch());
		TestTrue(TEXT("Owner-see decals do not batch"), !Decals[6].CanBatch() && !Decals[7].CanBatch());
		TestEqual(TEXT("The only decal of its key draws itself"), Decals[8].GetNumBatchedDecals(), 1);

		// The bounds of a merged component cover every decal of it (the farthest is at 800, 800).
		const FBox Bounds = Decals[0].GetBounds().GetBox();
		TestTrue(TEXT("Merged bounds cover every decal"), Bounds.IsInside(FVector(0, 0, 0)) && Bounds.IsInside(FVector(800, 800, 0)));
	}
	{
		// Destroy-after-fade with a fade out: single.
		TArray<FDecalSpec> FadeSpecs;
		FadeSpecs.Add({ .Material = MaterialA, .FadeDuration = 1.0f, .bDestroyOwnerAfterFade = true });
		TArray<FFastGeoDecalComponent> FadeDecals = MakeDecals(World, FadeSpecs);
		TestFalse(TEXT("Destroy-after-fade decals with a fade out do not batch"), FadeDecals[0].CanBatch());
	}

	// Batching off: every decal keeps its component.
	BatchingCVar->Set(0, ECVF_SetByCode);
	TestEqual(TEXT("FastGeo.Decal.Batching 0 merges nothing"), MakeDecals(World, Specs).Num(), Specs.Num());

	BatchingCVar->Set(PreviousBatching, ECVF_SetByCode);
	World->DestroyWorld(false);
	return true;
}

/**
 * Lifetime fades of FastGeo decals. The serialized bShouldFade is computed when the cell is built in the editor, where
 * FDecalDesc does not fade, so it is false in every cooked cell. The runtime value comes from the world
 * the decal renders in: game and PIE worlds fade, editor worlds do not. Before decals were primitives, BatchUpdateDecals
 * armed the fade from the fade duration alone.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFastGeoDecalFadeWorldTest, "System.FastGeo.Decals.FadeInGameWorlds", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::EditorContext)
bool FFastGeoDecalFadeWorldTest::RunTest(const FString& Parameters)
{
	UWorld* GameWorld = UWorld::CreateWorld(EWorldType::Game, false, TEXT("FastGeoDecalFadeGameWorld"));
	UWorld* EditorWorld = UWorld::CreateWorld(EWorldType::Editor, false, TEXT("FastGeoDecalFadeEditorWorld"));
	UTEST_NOT_NULL(TEXT("Game world"), GameWorld);
	UTEST_NOT_NULL(TEXT("Editor world"), EditorWorld);

	// The editor build of a cell, as the cook runs it.
	UDecalComponent* Component = NewObject<UDecalComponent>(EditorWorld);
	Component->SetFadeOut(1.0f, 2.0f, false);
	const FDecalDesc CookedDesc(Component);
	TestFalse(TEXT("The desc built in the editor does not fade (the serialized FastGeo value)"), CookedDesc.bShouldFade != 0);

	TestTrue(TEXT("FastGeo decals fade in game worlds"), FFastGeoDecalComponent::ShouldFadeInWorld(GameWorld));
	TestFalse(TEXT("FastGeo decals do not fade in editor worlds"), FFastGeoDecalComponent::ShouldFadeInWorld(EditorWorld));
	TestFalse(TEXT("No world, no fade"), FFastGeoDecalComponent::ShouldFadeInWorld(nullptr));

	EditorWorld->DestroyWorld(false);
	GameWorld->DestroyWorld(false);
	return true;
}

#endif
