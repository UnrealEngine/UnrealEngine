// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#include "CrossRig/RigMapperCrossRigPairFinder.h"

#if WITH_DEV_AUTOMATION_TESTS

/**
 * Covers the pure logic only: ComputeCoverage and BuildDraftAssetName. FindDefinitionsForPair and
 * CreateDraftDefinition need a live asset registry and package creation, which belongs with the Pair
 * Launcher widget's own testing rather than an automation test fixture here.
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRigMapperCoverageTest,
	"RigMapper.CrossRig.Coverage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperCoverageTest::RunTest(const FString& Parameters)
{
	const FRigMapperNameSet Available = { TEXT("a"), TEXT("b"), TEXT("c") };

	TestEqual(TEXT("Full overlap scores 1.0"), FRigMapperCrossRigPairFinder::ComputeCoverage({ TEXT("a"), TEXT("b") }, Available), 1.0);
	TestEqual(TEXT("Half overlap scores 0.5"), FRigMapperCrossRigPairFinder::ComputeCoverage({ TEXT("a"), TEXT("z") }, Available), 0.5);
	TestEqual(TEXT("No overlap scores 0.0"), FRigMapperCrossRigPairFinder::ComputeCoverage({ TEXT("x"), TEXT("y") }, Available), 0.0);

	// An empty request is undefined, not "fully covered" - reporting 1.0 here would let a definition with
	// no inputs at all sort above every real partial match.
	TestEqual(TEXT("Nothing to cover scores 0.0, not 1.0"), FRigMapperCrossRigPairFinder::ComputeCoverage({}, Available), 0.0);

	// Names leave the engine as text; casing must matter here for the same reason it matters everywhere
	// else names are compared in this project.
	TestEqual(TEXT("Coverage is case-sensitive"), FRigMapperCrossRigPairFinder::ComputeCoverage({ TEXT("A") }, Available), 0.0);

	// Coverage against an empty availability set is always zero, never a divide-by-zero.
	TestEqual(TEXT("An empty availability set yields 0.0"), FRigMapperCrossRigPairFinder::ComputeCoverage({ TEXT("a") }, FRigMapperNameSet()), 0.0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRigMapperDraftAssetNameTest,
	"RigMapper.CrossRig.DraftAssetName",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperDraftAssetNameTest::RunTest(const FString& Parameters)
{
	FRigMapperRigDescriptor SourceRig;
	SourceRig.SkeletalMesh = FSoftObjectPath(TEXT("/Game/Characters/FNL/SK_FNL_Face.SK_FNL_Face"));

	FRigMapperRigDescriptor TargetRig;
	TargetRig.SkeletalMesh = FSoftObjectPath(TEXT("/Game/MetaHumans/Amelia/Face_Archetype.Face_Archetype"));

	const FString AssetName = FRigMapperCrossRigPairFinder::BuildDraftAssetName(SourceRig, TargetRig);

	TestTrue(TEXT("The draft name includes the source mesh name"), AssetName.Contains(TEXT("SK_FNL_Face")));
	TestTrue(TEXT("The draft name includes the target mesh name"), AssetName.Contains(TEXT("Face_Archetype")));
	TestTrue(TEXT("The draft name is tagged as a RigMapper asset"), AssetName.EndsWith(TEXT("_RigMapper")));

	// Order matters: source first, target second, matching every other source/target pairing in this API.
	const int32 SourceIndex = AssetName.Find(TEXT("SK_FNL_Face"));
	const int32 TargetIndex = AssetName.Find(TEXT("Face_Archetype"));
	TestTrue(TEXT("The source mesh name appears before the target mesh name"), SourceIndex < TargetIndex);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
