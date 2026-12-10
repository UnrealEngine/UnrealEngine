// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DeformableEngineTestUtils.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableSolverLODProperties.h"
#include "Containers/Set.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::Chaos::Deformable::Private::SolverLODPropertiesTests
{
	const FName InvariantKey("TestLODInvariantKey");
	const FName LOD1OnlyKey("TestLOD1OnlyKey");

	/** Cloth LOD collection carrying the given solver keys on top of the default cloth grid properties. */
	TSharedRef<FManagedArrayCollection> MakeSolverLODTestClothLOD(const TArray<EngineTestUtils::FIntProperty>& SolverKeys)
	{
		EngineTestUtils::FClothGridParams Params;
		Params.bWithRenderMesh = false;
		const TSharedRef<FManagedArrayCollection> Collection = EngineTestUtils::MakeClothGrid(Params);
		for (const EngineTestUtils::FIntProperty& Key : SolverKeys)
		{
			EngineTestUtils::SetIntProperty(Collection, Key.Key, Key.Value);
		}
		return Collection;
	}

	/** Size LODInfo and replace the authored per-LOD collections, which drops the resolved collections so the getter re-resolves at NumLODs. */
	const TArray<TSharedRef<const FManagedArrayCollection>>& ResolveSolverLODTestAsset(UDeformableAsset& Asset, int32 NumLODs, TArray<FManagedArrayCollection>&& AuthoredLODs)
	{
		EngineTestUtils::SetNumLODInfos(Asset, NumLODs);
		Asset.SetDeformableCollections(MoveTemp(AuthoredLODs));
		return Asset.GetSolverPropertyCollections();
	}
}

// Every declared per-LOD key is listed exactly once
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableSolverLODPropertyNamesTest, "ChaosDeformable.Asset.SolverLODProperties.PropertyNames",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableSolverLODPropertyNamesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::SolverLODProperties;

	const TConstArrayView<FName> Names = GetPerLODPropertyNames();
	TestEqual(TEXT("Per-LOD key count"), Names.Num(), 6);
	TestTrue(TEXT("Lists NumIterations"), Names.Contains(NumIterationsName));
	TestTrue(TEXT("Lists MaxNumIterations"), Names.Contains(MaxNumIterationsName));
	TestTrue(TEXT("Lists NumSubsteps"), Names.Contains(NumSubstepsName));
	TestTrue(TEXT("Lists DynamicSubstepDeltaTime"), Names.Contains(DynamicSubstepDeltaTimeName));
	TestTrue(TEXT("Lists EnableNumSelfCollisionSubsteps"), Names.Contains(EnableNumSelfCollisionSubstepsName));
	TestTrue(TEXT("Lists NumSelfCollisionSubsteps"), Names.Contains(NumSelfCollisionSubstepsName));

	TSet<FName> Unique;
	for (const FName& Name : Names)
	{
		Unique.Add(Name);
	}
	TestEqual(TEXT("Keys are unique"), Unique.Num(), Names.Num());
	return true;
}

// UDeformableAsset per-LOD solver property resolution (ResolveSolverPropertyCollections through GetSolverPropertyCollections):
// authored LOD entry > first cloth piece > previous LOD; a winning entry is taken as a whole block; LOD-invariant keys only in LOD 0; authored LODs past the asset LOD count are ignored

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableSolverLODClothPieceKeysTest, "ChaosDeformable.Asset.SolverLODProperties.ClothPieceKeysUsedWithoutAuthoredEntry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableSolverLODClothPieceKeysTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using namespace UE::Chaos::Deformable::Private::SolverLODPropertiesTests;
	using namespace UE::Chaos::Deformable::SolverLODProperties;

	const TStrongObjectPtr<UChaosClothAsset> Cloth = MakeClothAsset({
		MakeSolverLODTestClothLOD({ { NumIterationsName, 3 }, { NumSubstepsName, 2 } }),
		MakeSolverLODTestClothLOD({ { NumIterationsName, 5 } }) });
	const TStrongObjectPtr<UDeformableAsset> Asset = MakeDeformableAsset({ Cloth.Get() });

	const TArray<TSharedRef<const FManagedArrayCollection>>& Resolved = ResolveSolverLODTestAsset(*Asset, 2, {});
	UTEST_EQUAL(TEXT("Resolved LOD count"), Resolved.Num(), 2);
	TestEqual(TEXT("LOD 0 NumIterations"), GetIntProperty(Resolved[0], NumIterationsName), 3);
	TestEqual(TEXT("LOD 0 NumSubsteps"), GetIntProperty(Resolved[0], NumSubstepsName), 2);
	TestEqual(TEXT("LOD 1 NumIterations"), GetIntProperty(Resolved[1], NumIterationsName), 5);
	// The cloth LOD 1 block wins as a whole, LOD 0's substeps aren't merged in
	TestFalse(TEXT("LOD 1 has no NumSubsteps"), HasProperty(Resolved[1], NumSubstepsName));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableSolverLODAuthoredBeatsClothTest, "ChaosDeformable.Asset.SolverLODProperties.AuthoredEntryBeatsClothPieceAsWholeBlock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableSolverLODAuthoredBeatsClothTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using namespace UE::Chaos::Deformable::Private::SolverLODPropertiesTests;
	using namespace UE::Chaos::Deformable::SolverLODProperties;

	const TStrongObjectPtr<UChaosClothAsset> Cloth = MakeClothAsset({
		MakeSolverLODTestClothLOD({ { NumIterationsName, 3 }, { NumSubstepsName, 2 } }),
		MakeSolverLODTestClothLOD({ { NumIterationsName, 5 } }) });
	const TStrongObjectPtr<UDeformableAsset> Asset = MakeDeformableAsset({ Cloth.Get() });

	TArray<FManagedArrayCollection> Authored;
	Authored.Add(MakePropertyCollection({ { NumIterationsName, 7 } }));
	const TArray<TSharedRef<const FManagedArrayCollection>>& Resolved = ResolveSolverLODTestAsset(*Asset, 2, MoveTemp(Authored));
	UTEST_EQUAL(TEXT("Resolved LOD count"), Resolved.Num(), 2);
	TestEqual(TEXT("LOD 0 NumIterations"), GetIntProperty(Resolved[0], NumIterationsName), 7);
	TestFalse(TEXT("LOD 0 has no NumSubsteps"), HasProperty(Resolved[0], NumSubstepsName));
	// No authored LOD 1 entry, the cloth piece LOD 1 beats the previous LOD
	TestEqual(TEXT("LOD 1 NumIterations"), GetIntProperty(Resolved[1], NumIterationsName), 5);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableSolverLODPreviousLODTest, "ChaosDeformable.Asset.SolverLODProperties.PreviousLODUsedWhenNoAuthoredOrClothEntry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableSolverLODPreviousLODTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using namespace UE::Chaos::Deformable::Private::SolverLODPropertiesTests;
	using namespace UE::Chaos::Deformable::SolverLODProperties;

	const TStrongObjectPtr<UChaosClothAsset> Cloth = MakeClothAsset({ MakeSolverLODTestClothLOD({ { NumIterationsName, 3 } }) });
	const TStrongObjectPtr<UDeformableAsset> Asset = MakeDeformableAsset({ Cloth.Get() });

	const TArray<TSharedRef<const FManagedArrayCollection>>& Resolved = ResolveSolverLODTestAsset(*Asset, 3, {});
	UTEST_EQUAL(TEXT("Resolved LOD count"), Resolved.Num(), 3);
	TestEqual(TEXT("LOD 0 NumIterations"), GetIntProperty(Resolved[0], NumIterationsName), 3);
	TestEqual(TEXT("LOD 1 NumIterations"), GetIntProperty(Resolved[1], NumIterationsName), 3);
	TestEqual(TEXT("LOD 2 NumIterations"), GetIntProperty(Resolved[2], NumIterationsName), 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableSolverLODPreviousLODChainTest, "ChaosDeformable.Asset.SolverLODProperties.PreviousLODChainsFromAuthoredEntry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableSolverLODPreviousLODChainTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using namespace UE::Chaos::Deformable::Private::SolverLODPropertiesTests;
	using namespace UE::Chaos::Deformable::SolverLODProperties;

	const TStrongObjectPtr<UDeformableAsset> Asset = MakeDeformableAsset({});

	TArray<FManagedArrayCollection> Authored;
	Authored.Add(MakePropertyCollection({ { NumIterationsName, 7 }, { NumSubstepsName, 4 } }));
	const TArray<TSharedRef<const FManagedArrayCollection>>& Resolved = ResolveSolverLODTestAsset(*Asset, 2, MoveTemp(Authored));
	UTEST_EQUAL(TEXT("Resolved LOD count"), Resolved.Num(), 2);
	TestEqual(TEXT("LOD 1 NumIterations"), GetIntProperty(Resolved[1], NumIterationsName), 7);
	TestEqual(TEXT("LOD 1 NumSubsteps"), GetIntProperty(Resolved[1], NumSubstepsName), 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableSolverLODInvariantKeysTest, "ChaosDeformable.Asset.SolverLODProperties.LODInvariantKeysOnlyInLOD0",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableSolverLODInvariantKeysTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using namespace UE::Chaos::Deformable::Private::SolverLODPropertiesTests;
	using namespace UE::Chaos::Deformable::SolverLODProperties;

	const TStrongObjectPtr<UDeformableAsset> Asset = MakeDeformableAsset({});

	TArray<FManagedArrayCollection> Authored;
	Authored.Add(MakePropertyCollection({ { NumIterationsName, 7 }, { InvariantKey, 42 } }));
	Authored.Add(MakePropertyCollection({ { NumIterationsName, 8 }, { LOD1OnlyKey, 1 } }));
	const TArray<TSharedRef<const FManagedArrayCollection>>& Resolved = ResolveSolverLODTestAsset(*Asset, 2, MoveTemp(Authored));
	UTEST_EQUAL(TEXT("Resolved LOD count"), Resolved.Num(), 2);
	TestEqual(TEXT("LOD 0 invariant key"), GetIntProperty(Resolved[0], InvariantKey), 42);
	TestFalse(TEXT("LOD 1 has no invariant key"), HasProperty(Resolved[1], InvariantKey));
	// Non per-LOD keys authored on another LOD are never resolved
	TestFalse(TEXT("LOD 0 has no LOD 1 only key"), HasProperty(Resolved[0], LOD1OnlyKey));
	TestFalse(TEXT("LOD 1 has no LOD 1 only key"), HasProperty(Resolved[1], LOD1OnlyKey));
	TestEqual(TEXT("LOD 1 NumIterations"), GetIntProperty(Resolved[1], NumIterationsName), 8);

	const TSharedPtr<const FManagedArrayCollection> Invariant = Asset->GetLODInvariantCollection();
	UTEST_TRUE(TEXT("LOD invariant collection"), Invariant.IsValid());
	TestTrue(TEXT("LOD invariant collection is the authored LOD 0"), Invariant.Get() == &Asset->GetDeformableCollections()[0].Get());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableSolverLODFirstClothPieceTest, "ChaosDeformable.Asset.SolverLODProperties.FirstClothPieceWithKeysWins",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableSolverLODFirstClothPieceTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using namespace UE::Chaos::Deformable::Private::SolverLODPropertiesTests;
	using namespace UE::Chaos::Deformable::SolverLODProperties;

	const TStrongObjectPtr<UChaosClothAsset> ClothWithoutKeys = MakeClothAsset({ MakeSolverLODTestClothLOD({}) });
	const TStrongObjectPtr<UChaosClothAsset> ClothA = MakeClothAsset({ MakeSolverLODTestClothLOD({ { NumIterationsName, 3 } }) });
	const TStrongObjectPtr<UChaosClothAsset> ClothB = MakeClothAsset({ MakeSolverLODTestClothLOD({ { NumIterationsName, 9 } }) });

	const TStrongObjectPtr<UDeformableAsset> SkipsEmpty = MakeDeformableAsset({ ClothWithoutKeys.Get(), ClothB.Get() });
	TestEqual(TEXT("Piece without keys is skipped"), GetIntProperty(ResolveSolverLODTestAsset(*SkipsEmpty, 1, {})[0], NumIterationsName), 9);

	const TStrongObjectPtr<UDeformableAsset> FirstWins = MakeDeformableAsset({ ClothA.Get(), ClothB.Get() });
	TestEqual(TEXT("First piece with keys wins"), GetIntProperty(ResolveSolverLODTestAsset(*FirstWins, 1, {})[0], NumIterationsName), 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableSolverLODAuthoredBeyondCountTest, "ChaosDeformable.Asset.SolverLODProperties.AuthoredLODsBeyondAssetLODCountIgnored",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableSolverLODAuthoredBeyondCountTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using namespace UE::Chaos::Deformable::Private::SolverLODPropertiesTests;
	using namespace UE::Chaos::Deformable::SolverLODProperties;

	const TStrongObjectPtr<UDeformableAsset> Asset = MakeDeformableAsset({});

	TArray<FManagedArrayCollection> Authored;
	Authored.Add(MakePropertyCollection({ { NumIterationsName, 1 } }));
	Authored.Add(MakePropertyCollection({ { NumIterationsName, 2 } }));
	Authored.Add(MakePropertyCollection({ { NumIterationsName, 3 } }));
	const TArray<TSharedRef<const FManagedArrayCollection>>& Resolved = ResolveSolverLODTestAsset(*Asset, 1, MoveTemp(Authored));
	UTEST_EQUAL(TEXT("Resolved LOD count"), Resolved.Num(), 1);
	TestEqual(TEXT("LOD 0 NumIterations"), GetIntProperty(Resolved[0], NumIterationsName), 1);
	TestEqual(TEXT("Authored collections kept"), Asset->GetDeformableCollections().Num(), 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeformableSolverLODNoSourcesTest, "ChaosDeformable.Asset.SolverLODProperties.NoSourcesResolvesOneEmptyLOD",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDeformableSolverLODNoSourcesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Chaos::Deformable::Private::EngineTestUtils;
	using namespace UE::Chaos::Deformable::SolverLODProperties;

	const TStrongObjectPtr<UDeformableAsset> Asset = MakeDeformableAsset({});
	const TArray<TSharedRef<const FManagedArrayCollection>>& Resolved = Asset->GetSolverPropertyCollections();
	UTEST_EQUAL(TEXT("Resolved LOD count"), Resolved.Num(), 1);
	for (const FName& Name : GetPerLODPropertyNames())
	{
		TestFalse(FString::Printf(TEXT("No %s"), *Name.ToString()), HasProperty(Resolved[0], Name));
	}
	return true;
}

#endif  // WITH_DEV_AUTOMATION_TESTS
