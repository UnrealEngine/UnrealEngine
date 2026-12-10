// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassCharactersTestFixtures.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "Engine/SkeletalMesh.h"
#include "MassCharacterTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/DataValidation.h"

UE_DISABLE_OPTIMIZATION_SHIP

/** The MinimumAllowedLOD checks of UMassCharacterISKMDataAsset::IsDataValid. */
namespace UE::MassCharacters::Tests::ISKMDataAsset
{

constexpr int32 ExpectedOnce = 1;
constexpr int32 TwoLODs = 2;

const TCHAR* const NegativeFloorText = TEXT("is negative");
const TCHAR* const OutOfRangeText = TEXT("is out of range");
const TCHAR* const NaniteText = TEXT("Nanite-enabled");
const TCHAR* const SplitText = TEXT("identical apart from MinimumAllowedLOD");

struct FISKMDataAssetTestBase : FAITestBase
{
protected:
	struct FValidation
	{
		EDataValidationResult Result = EDataValidationResult::NotValidated;
		TArray<FDataValidationContext::FIssue> Issues;

		int32 CountIssues(const EMessageSeverity::Type Severity, const TCHAR* const Text) const
		{
			int32 Count = 0;
			for (const FDataValidationContext::FIssue& Issue : Issues)
			{
				if (Issue.Severity == Severity && Issue.Message.ToString().Contains(Text))
				{
					++Count;
				}
			}
			return Count;
		}
	};

	FValidation Validate(TConstArrayView<FMassCharacterISKMMeshEntry> Entries)
	{
		UMassCharacterISKMDataAsset* const DataAsset = NewAutoDestroyObject<UMassCharacterISKMDataAsset>();
		DataAsset->SetMeshEntriesForTest(TArray<FMassCharacterISKMMeshEntry>(Entries));
		FDataValidationContext Context;
		FValidation Validation;
		Validation.Result = DataAsset->IsDataValid(Context);
		Validation.Issues = Context.GetIssues();
		return Validation;
	}

	/** A transient mesh with LODNum source models, which GetLODNum reports. */
	USkeletalMesh* MakeMeshWithLODs(const int32 LODNum)
	{
		USkeletalMesh* const Mesh = NewAutoDestroyObject<USkeletalMesh>();
		Mesh->SetNumSourceModels(LODNum);
		return Mesh;
	}

	static FMassCharacterISKMMeshEntry MakeEntry(USkinnedAsset* const SkinnedAsset, const int32 MinimumAllowedLOD)
	{
		FMassCharacterISKMMeshEntry Entry;
		Entry.SkinnedAsset = SkinnedAsset;
		Entry.MinimumAllowedLOD = MinimumAllowedLOD;
		return Entry;
	}
};


struct FISKMDataAssetNegativeFloorWarnsTest : FISKMDataAssetTestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 NegativeFloor = -1;
		constexpr int32 ZeroFloor = 0;
		const FMassCharacterISKMMeshEntry ZeroEntry[] = { MakeEntry(MakeMeshWithLODs(TwoLODs), ZeroFloor) };
		const FMassCharacterISKMMeshEntry NegativeEntry[] = { MakeEntry(MakeMeshWithLODs(TwoLODs), NegativeFloor) };
		const FMassCharacterISKMMeshEntry NegativeEntryWithoutAsset[] = { MakeEntry(nullptr, NegativeFloor) };

		AITEST_EQUAL("Setup: a zero floor is expected to raise no negative floor warning"
			, Validate(ZeroEntry).CountIssues(EMessageSeverity::Warning, NegativeFloorText), 0);

		const FValidation Negative = Validate(NegativeEntry);
		AITEST_EQUAL("A negative floor is expected to warn once", Negative.CountIssues(EMessageSeverity::Warning, NegativeFloorText), ExpectedOnce);
		AITEST_TRUE("A negative floor alone is expected to leave the asset valid", Negative.Result != EDataValidationResult::Invalid);

		AITEST_EQUAL("A negative floor is expected to warn once without a skinned asset"
			, Validate(NegativeEntryWithoutAsset).CountIssues(EMessageSeverity::Warning, NegativeFloorText), ExpectedOnce);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FISKMDataAssetNegativeFloorWarnsTest, "System.Mass.Characters.ISKMDataAsset.NegativeFloorWarns");


struct FISKMDataAssetOutOfRangeFloorFailsTest : FISKMDataAssetTestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 HighestValidFloor = TwoLODs - 1;
		const FMassCharacterISKMMeshEntry InRangeEntry[] = { MakeEntry(MakeMeshWithLODs(TwoLODs), HighestValidFloor) };
		const FMassCharacterISKMMeshEntry OutOfRangeEntry[] = { MakeEntry(MakeMeshWithLODs(TwoLODs), TwoLODs) };

		const FValidation InRange = Validate(InRangeEntry);
		AITEST_EQUAL("The highest LOD index is expected to be in range", InRange.CountIssues(EMessageSeverity::Error, OutOfRangeText), 0);
		AITEST_TRUE("An in-range floor is expected to leave the asset valid", InRange.Result != EDataValidationResult::Invalid);

		const FValidation OutOfRange = Validate(OutOfRangeEntry);
		AITEST_EQUAL("A floor at the LOD count is expected to fail once", OutOfRange.CountIssues(EMessageSeverity::Error, OutOfRangeText)
			, ExpectedOnce);
		AITEST_TRUE("An out-of-range floor is expected to make the asset invalid", OutOfRange.Result == EDataValidationResult::Invalid);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FISKMDataAssetOutOfRangeFloorFailsTest, "System.Mass.Characters.ISKMDataAsset.OutOfRangeFloorFails");


struct FISKMDataAssetNaniteFloorWarnsTest : FISKMDataAssetTestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 ZeroFloor = 0;
		constexpr int32 RaisedFloor = 1;
		USkeletalMesh* const NaniteMesh = MakeMeshWithLODs(TwoLODs);
		FMeshNaniteSettings NaniteSettings = NaniteMesh->GetNaniteSettings();
		NaniteSettings.bEnabled = true;
		NaniteMesh->SetNaniteSettings(NaniteSettings);
		AITEST_TRUE("Setup: the mesh is expected to report Nanite", NaniteMesh->IsNaniteEnabled());

		const FMassCharacterISKMMeshEntry ZeroEntry[] = { MakeEntry(NaniteMesh, ZeroFloor) };
		const FMassCharacterISKMMeshEntry RaisedEntry[] = { MakeEntry(NaniteMesh, RaisedFloor) };
		const FMassCharacterISKMMeshEntry RaisedNonNaniteEntry[] = { MakeEntry(MakeMeshWithLODs(TwoLODs), RaisedFloor) };

		AITEST_EQUAL("A zero floor on a Nanite mesh is expected not to warn", Validate(ZeroEntry).CountIssues(EMessageSeverity::Warning, NaniteText), 0);
		AITEST_EQUAL("A raised floor on a Nanite mesh is expected to warn once"
			, Validate(RaisedEntry).CountIssues(EMessageSeverity::Warning, NaniteText), ExpectedOnce);
		AITEST_EQUAL("A raised floor on a mesh without Nanite is expected not to warn"
			, Validate(RaisedNonNaniteEntry).CountIssues(EMessageSeverity::Warning, NaniteText), 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FISKMDataAssetNaniteFloorWarnsTest, "System.Mass.Characters.ISKMDataAsset.NaniteFloorWarns");


struct FISKMDataAssetFloorOnlySplitWarnsInEitherOrderTest : FISKMDataAssetTestBase
{
	virtual bool InstantTest() override
	{
		constexpr int32 NegativeFloor = -1;
		constexpr int32 ZeroFloor = 0;
		constexpr int32 RaisedFloor = 1;
		USkeletalMesh* const SharedMesh = MakeMeshWithLODs(TwoLODs);

		const FMassCharacterISKMMeshEntry RaisedSecond[] = { MakeEntry(SharedMesh, ZeroFloor), MakeEntry(SharedMesh, RaisedFloor) };
		const FMassCharacterISKMMeshEntry RaisedFirst[] = { MakeEntry(SharedMesh, RaisedFloor), MakeEntry(SharedMesh, ZeroFloor) };
		const FMassCharacterISKMMeshEntry SameFloor[] = { MakeEntry(SharedMesh, RaisedFloor), MakeEntry(SharedMesh, RaisedFloor) };
		const FMassCharacterISKMMeshEntry NegativeAndZero[] = { MakeEntry(SharedMesh, NegativeFloor), MakeEntry(SharedMesh, ZeroFloor) };
		const FMassCharacterISKMMeshEntry OtherMeshes[] = { MakeEntry(SharedMesh, ZeroFloor), MakeEntry(MakeMeshWithLODs(TwoLODs), RaisedFloor) };

		AITEST_EQUAL("A raised floor after an equal entry is expected to warn once"
			, Validate(RaisedSecond).CountIssues(EMessageSeverity::Warning, SplitText), ExpectedOnce);
		AITEST_EQUAL("A raised floor before an equal entry is expected to warn once"
			, Validate(RaisedFirst).CountIssues(EMessageSeverity::Warning, SplitText), ExpectedOnce);
		AITEST_EQUAL("Equal floors are expected not to warn", Validate(SameFloor).CountIssues(EMessageSeverity::Warning, SplitText), 0);
		AITEST_EQUAL("Floors equal once applied are expected not to warn"
			, Validate(NegativeAndZero).CountIssues(EMessageSeverity::Warning, SplitText), 0);
		AITEST_EQUAL("Entries of different meshes are expected not to warn"
			, Validate(OtherMeshes).CountIssues(EMessageSeverity::Warning, SplitText), 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FISKMDataAssetFloorOnlySplitWarnsInEitherOrderTest, "System.Mass.Characters.ISKMDataAsset.FloorOnlySplitWarnsInEitherOrder");

} // namespace UE::MassCharacters::Tests::ISKMDataAsset

UE_ENABLE_OPTIMIZATION_SHIP

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
