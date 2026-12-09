// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "PVCustomVersion.h"

#include "DataTypes/PVFoliageInfo.h"
#include "DataTypes/PVGraftInfo.h"

#include "Nodes/PVFoliagePaletteSettings.h"
#include "Nodes/PVGraftPaletteSettings.h"

#include "Tests/PVTestsCommon.h"

#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"

#define PV_VERSION_TEST(TestName) PV_SIMPLE_AUTOMATION_TEST(Versioning, TestName)

namespace PVVersionGateTests
{
	// FArchive::CustomVer returns -1 for a GUID the package never recorded, so an older asset arrives at
	// INDEX_NONE. Gates are written "UserDataVersion < X" for that reason.
	static_assert(INDEX_NONE < FPVCustomVersion::BeforeCustomVersionWasAdded,
		"An unversioned asset must sort below every gate, or a \"< X\" gate stops running on pre-version assets.");

	// Function-local, because an FSoftObjectPath global is dynamically initialised. These paths do not resolve, and
	// the migration reads whether a path is empty rather than whether it loads.
	const FSoftObjectPath& GetFirstMeshPath()
	{
		static const FSoftObjectPath Path(TEXT("/Game/PVVersionGateTests/FirstMesh.FirstMesh"));
		return Path;
	}

	const FSoftObjectPath& GetSecondMeshPath()
	{
		static const FSoftObjectPath Path(TEXT("/Game/PVVersionGateTests/SecondMesh.SecondMesh"));
		return Path;
	}

	UPVFoliagePaletteSettings* MakeFoliagePaletteAwaitingMigration(const int32 InUserDataVersion)
	{
		UPVFoliagePaletteSettings* Settings = NewObject<UPVFoliagePaletteSettings>();
		Settings->UserDataVersion = InUserDataVersion;

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Settings->bOverrideFoliage = true;
		Settings->FoliageMeshes = {TSoftObjectPtr<UObject>(GetFirstMeshPath()), TSoftObjectPtr<UObject>(GetSecondMeshPath())};
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		return Settings;
	}

	TArray<FPVDistributionConditions> MakeGraftConditions()
	{
		TArray<FPVDistributionConditions> Conditions;
		Conditions.Reserve(3);
		for (int32 Index = 0; Index < 3; ++Index)
		{
			Conditions.AddDefaulted_GetRef().Light = 0.1f * (Index + 1);
		}

		return Conditions;
	}

	UPVGraftPaletteSettings* MakeGraftPaletteAwaitingMigration(const int32 InUserDataVersion)
	{
		UPVGraftPaletteSettings* Settings = NewObject<UPVGraftPaletteSettings>();
		Settings->UserDataVersion = InUserDataVersion;

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		Settings->GrafterInfos = MakeGraftConditions();
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		return Settings;
	}

	int32 NumDeprecatedGraftInfos(const UPVGraftPaletteSettings& InSettings)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		return InSettings.GrafterInfos.Num();
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	}
}

PV_VERSION_TEST(FoliagePaletteMigrationRunsBelowItsGate)
{
	using namespace PVVersionGateTests;

	UPVFoliagePaletteSettings* Settings = MakeFoliagePaletteAwaitingMigration(FPVCustomVersion::PaletteDeprecationsVersionGated - 1);
	UTEST_TRUE("Nothing has been migrated yet", Settings->FoliageInfos.IsEmpty());

	Settings->PostLoad();

	UTEST_EQUAL("One info per deprecated mesh", Settings->FoliageInfos.Num(), 2);
	UTEST_EQUAL("The first mesh keeps its slot", Settings->FoliageInfos[0].Mesh.ToSoftObjectPath(), GetFirstMeshPath());
	UTEST_EQUAL("The second mesh keeps its slot", Settings->FoliageInfos[1].Mesh.ToSoftObjectPath(), GetSecondMeshPath());
	UTEST_FALSE("A row carrying a mesh path is not a placement mask", Settings->FoliageInfos[0].bUseAsMask);
	UTEST_FALSE("For every row", Settings->FoliageInfos[1].bUseAsMask);

	return true;
}

PV_VERSION_TEST(AnEmptyLegacyFoliageMeshMigratesAsAPlacementMask)
{
	using namespace PVVersionGateTests;

	UPVFoliagePaletteSettings* Settings = MakeFoliagePaletteAwaitingMigration(FPVCustomVersion::PaletteDeprecationsVersionGated - 1);

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	Settings->FoliageMeshes.Add(TSoftObjectPtr<UObject>());
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	Settings->PostLoad();

	UTEST_EQUAL("One info per deprecated mesh", Settings->FoliageInfos.Num(), 3);
	UTEST_FALSE("A row carrying a mesh path stays a mesh", Settings->FoliageInfos[0].bUseAsMask);
	UTEST_TRUE("A row with no mesh becomes a placement mask", Settings->FoliageInfos[2].bUseAsMask);

	return true;
}

PV_VERSION_TEST(FoliagePaletteMigrationIsSkippedAtTheLatestVersion)
{
	using namespace PVVersionGateTests;

	UPVFoliagePaletteSettings* Settings = MakeFoliagePaletteAwaitingMigration(FPVCustomVersion::LatestVersion);

	Settings->PostLoad();

	UTEST_TRUE("An asset already at the latest version is left alone", Settings->FoliageInfos.IsEmpty());

	return true;
}

PV_VERSION_TEST(NeitherPaletteMigratesAtExactlyItsOwnGate)
{
	using namespace PVVersionGateTests;

	constexpr int32 AtTheGate = FPVCustomVersion::PaletteDeprecationsVersionGated;
	static_assert(AtTheGate != FPVCustomVersion::LatestVersion,
		"This case must sit strictly below LatestVersion, or it repeats the at-the-latest-version tests. Retarget it "
		"at the next entry the palette gates move to.");

	UPVFoliagePaletteSettings* FoliagePalette = MakeFoliagePaletteAwaitingMigration(AtTheGate);
	FoliagePalette->PostLoad();
	UTEST_TRUE("A foliage palette stamped exactly at its gate does not migrate again", FoliagePalette->FoliageInfos.IsEmpty());

	UPVGraftPaletteSettings* GraftPalette = MakeGraftPaletteAwaitingMigration(AtTheGate);

	const int32 DeprecatedCount = NumDeprecatedGraftInfos(*GraftPalette);
	UTEST_TRUE("The deprecated graft array is populated", DeprecatedCount > 0);

	GraftPalette->GraftInfos.Reset();
	GraftPalette->GraftInfos.AddDefaulted_GetRef().Attributes.Light = 0.42f;

	GraftPalette->PostLoad();

	UTEST_EQUAL("A graft palette stamped exactly at its gate keeps what was authored", GraftPalette->GraftInfos.Num(), 1);
	UTEST_EQUAL("Verbatim", GraftPalette->GraftInfos[0].Attributes.Light, 0.42f);
	UTEST_EQUAL("And leaves the deprecated array where a re-save would still carry it",
		NumDeprecatedGraftInfos(*GraftPalette), DeprecatedCount);

	return true;
}

PV_VERSION_TEST(FoliagePaletteMigrationLeavesAuthoredInfosAlone)
{
	using namespace PVVersionGateTests;

	UPVFoliagePaletteSettings* Settings = MakeFoliagePaletteAwaitingMigration(FPVCustomVersion::PaletteDeprecationsVersionGated - 1);
	Settings->FoliageInfos.AddDefaulted_GetRef().Attributes.Light = 0.75f;

	Settings->PostLoad();

	UTEST_EQUAL("The authored palette survives", Settings->FoliageInfos.Num(), 1);
	UTEST_EQUAL("Verbatim", Settings->FoliageInfos[0].Attributes.Light, 0.75f);

	return true;
}

PV_VERSION_TEST(GraftPaletteMigrationRunsBelowItsGate)
{
	using namespace PVVersionGateTests;

	UPVGraftPaletteSettings* Settings = MakeGraftPaletteAwaitingMigration(FPVCustomVersion::PaletteDeprecationsVersionGated - 1);

	const TArray<FPVDistributionConditions> Expected = MakeGraftConditions();
	UTEST_EQUAL("The deprecated array is populated", NumDeprecatedGraftInfos(*Settings), Expected.Num());

	UTEST_EQUAL("The constructor seeded one entry for the migration to replace", Settings->GraftInfos.Num(), 1);

	Settings->PostLoad();

	UTEST_EQUAL("One graft per deprecated row, replacing what the constructor seeded", Settings->GraftInfos.Num(), Expected.Num());

	for (int32 GraftIndex = 0; GraftIndex < Expected.Num(); ++GraftIndex)
	{
		const FString What = FString::Printf(TEXT("Graft %d"), GraftIndex);
		UTEST_EQUAL(What + TEXT(" keeps its conditions"), Settings->GraftInfos[GraftIndex].Attributes.Light, Expected[GraftIndex].Light);
		UTEST_FALSE(What + TEXT(" migrates as a real graft rather than a mask"), Settings->GraftInfos[GraftIndex].bUseAsMask);
	}

	UTEST_EQUAL("The deprecated array is cleared once it has been read", NumDeprecatedGraftInfos(*Settings), 0);

	return true;
}

PV_VERSION_TEST(GraftPaletteMigrationIsSkippedAtTheLatestVersion)
{
	using namespace PVVersionGateTests;

	UPVGraftPaletteSettings* Settings = MakeGraftPaletteAwaitingMigration(FPVCustomVersion::LatestVersion);

	const int32 ConstructedGraftInfoCount = Settings->GraftInfos.Num();
	const int32 DeprecatedCount = NumDeprecatedGraftInfos(*Settings);
	UTEST_TRUE("The deprecated array is populated", DeprecatedCount > 0);

	Settings->PostLoad();

	UTEST_EQUAL("The authored grafts survive", Settings->GraftInfos.Num(), ConstructedGraftInfoCount);
	UTEST_EQUAL("And the deprecated array is left untouched", NumDeprecatedGraftInfos(*Settings), DeprecatedCount);

	return true;
}

PV_VERSION_TEST(ApplyDeprecationStampsTheNodeSoAGateFiresOnlyOnce)
{
	using namespace PVVersionGateTests;

	UPVGraftPaletteSettings* Settings = MakeGraftPaletteAwaitingMigration(INDEX_NONE);
	Settings->PostLoad();
	UTEST_EQUAL("The first load migrated", Settings->GraftInfos.Num(), 3);

	Settings->ApplyDeprecation(/*InOutNode=*/nullptr);
	UTEST_EQUAL("Deprecation stamps the node with the version this build would save it under",
		Settings->UserDataVersion, static_cast<int32>(FPVCustomVersion::LatestVersion));

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	Settings->GrafterInfos = MakeGraftConditions();
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	Settings->GraftInfos.Reset();
	Settings->GraftInfos.AddDefaulted_GetRef().Attributes.Light = 0.9f;

	Settings->PostLoad();

	UTEST_EQUAL("A re-saved asset does not migrate a second time", Settings->GraftInfos.Num(), 1);
	UTEST_EQUAL("So what was authored after the first migration survives", Settings->GraftInfos[0].Attributes.Light, 0.9f);

	return true;
}

PV_VERSION_TEST(AnAssetPredatingTheCustomVersionStillMigrates)
{
	using namespace PVVersionGateTests;

	UPVFoliagePaletteSettings* FoliagePalette = MakeFoliagePaletteAwaitingMigration(INDEX_NONE);
	FoliagePalette->PostLoad();
	UTEST_EQUAL("The foliage palette migrated", FoliagePalette->FoliageInfos.Num(), 2);

	UPVGraftPaletteSettings* GraftPalette = MakeGraftPaletteAwaitingMigration(INDEX_NONE);
	GraftPalette->PostLoad();
	UTEST_EQUAL("The graft palette migrated", GraftPalette->GraftInfos.Num(), 3);
	UTEST_EQUAL("And cleared what it read", NumDeprecatedGraftInfos(*GraftPalette), 0);

	return true;
}

#undef PV_VERSION_TEST

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
