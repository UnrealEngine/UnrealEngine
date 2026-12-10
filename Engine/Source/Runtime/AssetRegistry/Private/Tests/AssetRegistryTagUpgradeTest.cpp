// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryTagUpgrade.h"
#include "Misc/AutomationTest.h"
#include "UObject/ObjectVersion.h"
#include "UObject/TopLevelAssetPath.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::AssetRegistry::TagUpgradeTest
{
	// A fake class path used only by these tests. It never matches a real asset class, so registering an upgrader for it does not affect real gathering
	static const FTopLevelAssetPath UpgraderTestClassPath(TEXT("/Script/AssetRegistryTagUpgradeTests"), TEXT("UpgraderTestType"));
	static const FName TestTagName(TEXT("TagUpgradeTestTag"));

	static void UpgradeTestTag(FTagUpgradeContext& Context)
	{
		const FString Value = Context.GetAssetData().GetTagValueRef<FString>(TestTagName);
		if (Value == TEXT("OldValue"))
		{
			Context.AddTagToUpdate(UObject::FAssetRegistryTag(TestTagName, TEXT("NewValue"),
				UObject::FAssetRegistryTag::ETagType::TT_Alphabetical));
		}
	}

	static FAssetData MakeTestAsset(FTopLevelAssetPath ClassPath, FName TagName, const TCHAR* TagValue)
	{
		FAssetDataTagMap Tags;
		Tags.Add(TagName, TagValue);
		return FAssetData(FName(TEXT("/Game/Test/TagUpgradeAsset")), FName(TEXT("/Game/Test")), FName(TEXT("TagUpgradeAsset")),
			ClassPath, MoveTemp(Tags));
	}
}

// Demonstrates the tag-upgrade registration API: registering an upgrader for a class and querying it back.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetRegistryTagUpgradeRegistrationTest,
	"System.AssetRegistry.TagUpgrade.Registration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAssetRegistryTagUpgradeRegistrationTest::RunTest(const FString& Parameters)
{
	using namespace UE::AssetRegistry;
	using namespace UE::AssetRegistry::TagUpgradeTest;

	FTagUpgraderRegistry& Registry = FTagUpgraderRegistry::Get();

	FTagUpgrader Upgrader;
	Upgrader.ClassPath = UpgraderTestClassPath;
	Upgrader.UpgradeFn = &UpgradeTestTag;
	Registry.Register(Upgrader);

	TestTrue(TEXT("HasAnyUpgraders is true once something is registered"), Registry.HasAnyUpgraders());

	TArray<FTagUpgrader> Found;
	Registry.FindForClass(UpgraderTestClassPath, Found);
	TestEqual(TEXT("Exactly one upgrader is registered for the test class"), Found.Num(), 1);
	if (Found.Num() == 1)
	{
		TestTrue(TEXT("The registered function is the one we registered"), Found[0].UpgradeFn == &UpgradeTestTag);
	}

	// FindForClass is an exact-class-path lookup.
	TArray<FTagUpgrader> Unrelated;
	Registry.FindForClass(FTopLevelAssetPath(TEXT("/Script/AssetRegistryTagUpgradeTests"), TEXT("UnregisteredType")), Unrelated);
	TestEqual(TEXT("No upgraders for an unregistered class"), Unrelated.Num(), 0);

	// Registration is idempotent for a matching upgrader, so re-registering does not duplicate.
	Registry.Register(Upgrader);
	TArray<FTagUpgrader> FoundAgain;
	Registry.FindForClass(UpgraderTestClassPath, FoundAgain);
	TestEqual(TEXT("Re-registering the same upgrader does not create a duplicate"), FoundAgain.Num(), 1);

	return true;
}

// Demonstrates a tag upgrader tag fixup that runs without any reflection, and is a no-op once the tag is already in the upgraded form.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetRegistryTagUpgradeUpgraderExecutionTest,
	"System.AssetRegistry.TagUpgrade.UpgraderExecution",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAssetRegistryTagUpgradeUpgraderExecutionTest::RunTest(const FString& Parameters)
{
	using namespace UE::AssetRegistry;
	using namespace UE::AssetRegistry::TagUpgradeTest;

	// An asset whose tag is in the old format is upgraded.
	{
		FAssetData AssetData = MakeTestAsset(UpgraderTestClassPath, TestTagName, TEXT("OldValue"));

		TArray<UObject::FAssetRegistryTag> TagsToModify;
		UObject::FPostLoadAssetRegistryTagsContext PostLoadContext(AssetData, TagsToModify, /*bCanCreateObjects*/ false);
		FTagUpgradeContext UpgradeContext(PostLoadContext, TConstArrayView<FPackageCustomVersion>(), FPackageFileVersion());

		UpgradeTestTag(UpgradeContext);

		TestEqual(TEXT("Old-format tag produces one tag update"), TagsToModify.Num(), 1);
		if (TagsToModify.Num() == 1)
		{
			TestTrue(TEXT("Updated tag has the expected name"), TagsToModify[0].Name == TestTagName);
			TestEqual(TEXT("Updated tag has the upgraded value"), TagsToModify[0].Value, FString(TEXT("NewValue")));
		}
	}

	// An asset already in the new format is left untouched.
	{
		FAssetData AssetData = MakeTestAsset(UpgraderTestClassPath, TestTagName, TEXT("NewValue"));

		TArray<UObject::FAssetRegistryTag> TagsToModify;
		UObject::FPostLoadAssetRegistryTagsContext PostLoadContext(AssetData, TagsToModify, /*bCanCreateObjects*/ false);
		FTagUpgradeContext UpgradeContext(PostLoadContext, TConstArrayView<FPackageCustomVersion>(), FPackageFileVersion());

		UpgradeTestTag(UpgradeContext);

		TestEqual(TEXT("Already-upgraded tag produces no updates"), TagsToModify.Num(), 0);
	}

	return true;
}

// Demonstrates legacy reflection based upgrade version gates.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetRegistryTagUpgradeReflectionVersionGateTest,
	"System.AssetRegistry.TagUpgrade.ReflectionVersionGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAssetRegistryTagUpgradeReflectionVersionGateTest::RunTest(const FString& Parameters)
{
	using namespace UE::AssetRegistry;

	const FPackageFileVersion LegacyVersion(0,
		(EUnrealEngineObjectCurrentVersion)((int32)ShortClassPathTagsFixedVersion - 1));
	TestTrue(TEXT("Legacy package may need reflection-based fixup"), PackageMayNeedReflectionBasedTagFixup(LegacyVersion));

	// Packages saved at this version can still contain short class names in their tags (class paths in tags came later).
	const FPackageFileVersion TrackObjectExportIsInheritedVersion(0, EUnrealEngineObjectUE5Version::TRACK_OBJECT_EXPORT_IS_INHERITED);
	TestTrue(TEXT("Package saved at TRACK_OBJECT_EXPORT_IS_INHERITED may still have short class names"),
		PackageMayNeedReflectionBasedTagFixup(TrackObjectExportIsInheritedVersion));

	const FPackageFileVersion AtVersion(0,
		(EUnrealEngineObjectCurrentVersion)((int32)ShortClassPathTagsFixedVersion));
	TestFalse(TEXT("Package at the normalization version does not need reflection-based fixup"), PackageMayNeedReflectionBasedTagFixup(AtVersion));

	const FPackageFileVersion NewerVersion(0,
		(EUnrealEngineObjectCurrentVersion)((int32)ShortClassPathTagsFixedVersion + 1));
	TestFalse(TEXT("Newer package does not need reflection-based fixup"), PackageMayNeedReflectionBasedTagFixup(NewerVersion));

	TestTrue(TEXT("Unknown package version conservatively needs reflection-based fixup"), PackageMayNeedReflectionBasedTagFixup(FPackageFileVersion()));

	return true;
}

// Demonstrates the per-upgrader version gates
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetRegistryTagUpgradeVersionGatesTest,
	"System.AssetRegistry.TagUpgrade.VersionGates",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAssetRegistryTagUpgradeVersionGatesTest::RunTest(const FString& Parameters)
{
	using namespace UE::AssetRegistry;
	using namespace UE::AssetRegistry::TagUpgradeTest;

	// File versions either side of the format-normalization milestone that the engine upgraders gate on.
	const FPackageFileVersion OldFileVersion(0, (EUnrealEngineObjectCurrentVersion)((int32)ShortClassPathTagsFixedVersion - 1));
	const FPackageFileVersion AtFileVersion(0, (EUnrealEngineObjectCurrentVersion)((int32)ShortClassPathTagsFixedVersion));
	// The latest shipped file version, representing fully up-to-date content.
	const FPackageFileVersion LatestFileVersion(0, EUnrealEngineObjectUE5Version::AUTOMATIC_VERSION);
	const FGuid CustomGuid(0x11111111, 0x22222222, 0x33333333, 0x44444444);

	auto ShouldRun = [](TConstArrayView<FPackageCustomVersion> CustomVersions, FPackageFileVersion FileVersion, const FTagUpgrader& Upgrader)
	{
		FAssetData AssetData = MakeTestAsset(UpgraderTestClassPath, TestTagName, TEXT("OldValue"));
		TArray<UObject::FAssetRegistryTag> TagsToModify;
		UObject::FPostLoadAssetRegistryTagsContext PostLoadContext(AssetData, TagsToModify, /*bCanCreateObjects*/ false);
		FTagUpgradeContext Context(PostLoadContext, CustomVersions, FileVersion);
		return Upgrader.ShouldRunForPackage(Context);
	};

	TArray<FPackageCustomVersion> OldCustom;    // package references the gated custom version at an old revision
	OldCustom.Emplace(CustomGuid, 5);
	TArray<FPackageCustomVersion> ResavedCustom; // package references it at a revision past the threshold
	ResavedCustom.Emplace(CustomGuid, 12);
	const TArray<FPackageCustomVersion> NoCustom; // package does not reference the gated custom version at all

	// File-version gate only
	{
		FTagUpgrader FileGated;
		FileGated.ClassPath = UpgraderTestClassPath;
		FileGated.UpgradeFn = &UpgradeTestTag;
		FileGated.RunForPackagesSavedBefore = ShortClassPathTagsFixedVersion;

		TestTrue(TEXT("File-gated upgrader runs for a package saved before the milestone"), ShouldRun(NoCustom, OldFileVersion, FileGated));
		TestFalse(TEXT("File-gated upgrader is skipped for a package saved at the milestone"), ShouldRun(NoCustom, AtFileVersion, FileGated));
		TestFalse(TEXT("File-gated upgrader is skipped for an up-to-date package"), ShouldRun(NoCustom, LatestFileVersion, FileGated));
	}

	// Default file gate (RunForPackagesSavedBefore unset == AUTOMATIC_VERSION_PLUS_ONE): never skips on file version.
	{
		FTagUpgrader UngatedByFile;
		UngatedByFile.ClassPath = UpgraderTestClassPath;
		UngatedByFile.UpgradeFn = &UpgradeTestTag;

		TestTrue(TEXT("Upgrader with the default file gate runs even for the latest file version"), ShouldRun(NoCustom, LatestFileVersion, UngatedByFile));
	}

	// All three version mechanisms set together on one upgrader. Neither gate satisfied -> run; either satisfied -> skip.
	{
		FTagUpgrader AllGated;
		AllGated.ClassPath = UpgraderTestClassPath;
		AllGated.UpgradeFn = &UpgradeTestTag;
		AllGated.RunForPackagesSavedBefore = ShortClassPathTagsFixedVersion;
		AllGated.VersionGuid = CustomGuid;
		AllGated.RunIfVersionBelow = 10;

		// Old file AND old custom version: neither gate trips, so the upgrader runs.
		TestTrue(TEXT("Fully-gated upgrader runs when both the file and custom versions are old"),
			ShouldRun(OldCustom, OldFileVersion, AllGated));

		// Modern file version alone skips, even though the custom version would still permit the upgrade.
		TestFalse(TEXT("Fully-gated upgrader is skipped by the file gate despite an old custom version"),
			ShouldRun(OldCustom, AtFileVersion, AllGated));

		// Resaved custom version alone skips, even though the file version would still permit the upgrade.
		TestFalse(TEXT("Fully-gated upgrader is skipped by the custom gate despite an old file version"),
			ShouldRun(ResavedCustom, OldFileVersion, AllGated));

		// Old file version and a package that never referenced the custom version (GetCustomVersion == INDEX_NONE): runs.
		TestTrue(TEXT("Fully-gated upgrader runs when the package omits the gated custom version"),
			ShouldRun(NoCustom, OldFileVersion, AllGated));

		// Both gates satisfied: still skipped.
		TestFalse(TEXT("Fully-gated upgrader is skipped when both version gates are satisfied"),
			ShouldRun(ResavedCustom, AtFileVersion, AllGated));
	}

	return true;
}

// Demonstrates reflection-free legacy searchable-property fixups used to process old packages off the game thread
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetRegistryTagUpgradeSearchablePropertyFixupsTest,
	"System.AssetRegistry.TagUpgrade.SearchablePropertyFixups",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAssetRegistryTagUpgradeSearchablePropertyFixupsTest::RunTest(const FString& Parameters)
{
	using namespace UE::AssetRegistry;

	const FName SoftTagName(TEXT("SoftObjectTag"));
	const FName ObjectTagName(TEXT("ObjectTag"));
	const FTopLevelAssetPath ObjectPropertyClassPath(TEXT("/Script/Engine"), TEXT("Texture2D"));

	TArray<FSearchablePropertyTagFixup> Fixups;
	{
		FSearchablePropertyTagFixup& SoftFixup = Fixups.AddDefaulted_GetRef();
		SoftFixup.PropertyName = SoftTagName;
		SoftFixup.bSoftObjectProperty = true;
		FSearchablePropertyTagFixup& ObjectFixup = Fixups.AddDefaulted_GetRef();
		ObjectFixup.PropertyName = ObjectTagName;
		ObjectFixup.ObjectPropertyClassPath = ObjectPropertyClassPath;
	}

	// Runs the fixups on an asset with the given tag values and returns the resulting tag updates
	auto RunFixups = [&Fixups, SoftTagName, ObjectTagName](const TCHAR* SoftValue, const TCHAR* ObjectValue)
	{
		// FAssetData does not allow empty tag values so an absent tag reads back as an empty value
		FAssetDataTagMap Tags;
		if (*SoftValue)
		{
			Tags.Add(SoftTagName, SoftValue);
		}
		if (*ObjectValue)
		{
			Tags.Add(ObjectTagName, ObjectValue);
		}
		FAssetData AssetData(FName(TEXT("/Game/Test/FixupAsset")), FName(TEXT("/Game/Test")), FName(TEXT("FixupAsset")),
			FTopLevelAssetPath(TEXT("/Script/AssetRegistryTagUpgradeTests"), TEXT("FixupTestType")), MoveTemp(Tags));
		TArray<UObject::FAssetRegistryTag> TagsToModify;
		UObject::FPostLoadAssetRegistryTagsContext Context(AssetData, TagsToModify, /*bCanCreateObjects*/ false);
		ApplySearchablePropertyTagFixups(Fixups, Context);
		return TagsToModify;
	};
	auto FindUpdate = [](const TArray<UObject::FAssetRegistryTag>& TagsToModify, FName TagName) -> const UObject::FAssetRegistryTag*
	{
		return TagsToModify.FindByPredicate([TagName](const UObject::FAssetRegistryTag& Tag) { return Tag.Name == TagName; });
	};

	// Legacy export path formats are normalized
	{
		TArray<UObject::FAssetRegistryTag> TagsToModify = RunFixups(TEXT("Texture2D'/Game/Test/T.T'"), TEXT("Texture2D'/Game/Test/T.T'"));
		TestEqual(TEXT("Both legacy tags are updated"), TagsToModify.Num(), 2);
		if (const UObject::FAssetRegistryTag* SoftUpdate = FindUpdate(TagsToModify, SoftTagName))
		{
			TestEqual(TEXT("Soft object tag is reduced to the object path"), SoftUpdate->Value, FString(TEXT("/Game/Test/T.T")));
		}
		else
		{
			AddError(TEXT("Soft object tag was not updated"));
		}
		if (const UObject::FAssetRegistryTag* ObjectUpdate = FindUpdate(TagsToModify, ObjectTagName))
		{
			TestEqual(TEXT("Object tag gets the full class path"), ObjectUpdate->Value,
				FString(TEXT("/Script/Engine.Texture2D'/Game/Test/T.T'")));
		}
		else
		{
			AddError(TEXT("Object tag was not updated"));
		}
	}

	// Values that are already normalized, empty, or None are left alone
	{
		TestEqual(TEXT("Normalized values are not updated"),
			RunFixups(TEXT("/Game/Test/T.T"), TEXT("/Script/Engine.Texture2D'/Game/Test/T.T'")).Num(), 0);
		TestEqual(TEXT("None and empty values are not updated"), RunFixups(TEXT(""), TEXT("None")).Num(), 0);
	}

	// A class without searchable properties needs no fixups and never needs to defer
	{
		TArray<FSearchablePropertyTagFixup> ObjectClassFixups;
		TestTrue(TEXT("UObject's fixups can be collected without creating objects"),
			TryGetSearchablePropertyTagFixups(UObject::StaticClass(), /*bCanCreateObjects*/ false, ObjectClassFixups));
		TestEqual(TEXT("UObject has no searchable property fixups"), ObjectClassFixups.Num(), 0);
	}

	return true;
}

// Demonstrates that the upgrader registry can signal when new upgraders have been added.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetRegistryTagUpgradeRegistrationGenerationTest,
	"System.AssetRegistry.TagUpgrade.RegistrationGeneration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAssetRegistryTagUpgradeRegistrationGenerationTest::RunTest(const FString& Parameters)
{
	using namespace UE::AssetRegistry;
	using namespace UE::AssetRegistry::TagUpgradeTest;

	FTagUpgraderRegistry& Registry = FTagUpgraderRegistry::Get();
	const uint32 GenerationBefore = Registry.GetRegistrationGeneration();

	FTagUpgrader Upgrader;
	Upgrader.ClassPath = UpgraderTestClassPath;
	Upgrader.UpgradeFn = &UpgradeTestTag;
	Registry.Register(Upgrader);

	TestNotEqual(TEXT("Registering an upgrader changes the registration generation"),
		Registry.GetRegistrationGeneration(), GenerationBefore);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
