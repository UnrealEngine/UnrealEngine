// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Curves/CurveFloat.h"
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "PackageTools.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

// Renaming a single asset out of a package should preserve the package's PersistentGuid on the destination
// package and assign a new GUID to the old package (whether or not a redirector is left behind), but must
// not steal the PersistentGuid when other non-redirector assets still remain in the old package.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FRenameSingleObjectPersistentGuidTest,
	"System.Editor.UnrealEd.ObjectTools.RenameSingleObjectPersistentGuid",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRenameSingleObjectPersistentGuidTest::RunTest(const FString& Parameters)
{
	const FString RootPath = FString::Printf(TEXT("/ObjectToolsRenameGuidTest%s/"), *FGuid::NewGuid().ToString());
	const FString ContentPath = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / RootPath.Mid(1));
	FPackageName::RegisterMountPoint(RootPath, ContentPath);

	TArray<UPackage*> PackagesToUnload;
	ON_SCOPE_EXIT
	{
		if (!PackagesToUnload.IsEmpty())
		{
			UPackageTools::FUnloadPackageParams UnloadParams(PackagesToUnload);
			UnloadParams.bUnloadDirtyPackages = true;
			UnloadParams.bResetTransBuffer = false;
			UPackageTools::UnloadPackages(UnloadParams);
		}
		FPackageName::UnRegisterMountPoint(RootPath, ContentPath);
		IFileManager::Get().DeleteDirectory(*ContentPath, /*RequireExists*/ false, /*Tree*/ true);
	};

	auto RenameAssetToPackage = [this, &RootPath, &PackagesToUnload](UObject* Asset, const TCHAR* NewPackageShortName, const TCHAR* NewAssetName, bool bLeaveRedirector) -> UPackage*
	{
		ObjectTools::FPackageGroupName PGN;
		PGN.PackageName = RootPath + NewPackageShortName;
		PGN.ObjectName = NewAssetName;
		TSet<UPackage*> PackagesUserRefusedToFullyLoad;
		FText ErrorMessage;
		const bool bRenamed = ObjectTools::RenameSingleObject(Asset, PGN, PackagesUserRefusedToFullyLoad, ErrorMessage, nullptr, bLeaveRedirector);
		TestTrue(FString::Printf(TEXT("RenameSingleObject to '%s.%s' should succeed (%s)"), NewPackageShortName, NewAssetName, *ErrorMessage.ToString()), bRenamed);
		UPackage* NewPackage = Asset->GetOutermost();
		if (NewPackage)
		{
			PackagesToUnload.AddUnique(NewPackage);
		}
		return NewPackage;
	};

	auto RenameAsset = [&RenameAssetToPackage](UObject* Asset, const TCHAR* NewAssetName, bool bLeaveRedirector) -> UPackage*
	{
		return RenameAssetToPackage(Asset, NewAssetName, NewAssetName, bLeaveRedirector);
	};

	// Case 1: Single asset renamed with redirector -> NewPackage keeps original GUID, OldPackage gets a new GUID
	{
		UPackage* OldPackage = CreatePackage(*(RootPath + TEXT("SingleWithRedirector_Old")));
		PackagesToUnload.AddUnique(OldPackage);
		UCurveFloat* Asset = NewObject<UCurveFloat>(OldPackage, TEXT("SingleWithRedirector_Old"), RF_Public | RF_Standalone);
		const FGuid OriginalGuid = OldPackage->GetPersistentGuid();
		UTEST_TRUE(TEXT("Original package GUID should be valid"), OriginalGuid.IsValid());

		UPackage* NewPackage = RenameAsset(Asset, TEXT("SingleWithRedirector_New"), /*bLeaveRedirector*/ true);
		UTEST_NOT_NULL(TEXT("NewPackage should be valid"), NewPackage);
		UTEST_NOT_EQUAL(TEXT("Single asset with redirector moved to a new package"), NewPackage, OldPackage);
		UTEST_EQUAL(TEXT("NewPackage keeps original PersistentGuid when redirector is left behind"), NewPackage->GetPersistentGuid(), OriginalGuid);
		UTEST_NOT_EQUAL(TEXT("OldPackage (redirector) receives a new PersistentGuid"), OldPackage->GetPersistentGuid(), OriginalGuid);
		UTEST_TRUE(TEXT("OldPackage new PersistentGuid is valid"), OldPackage->GetPersistentGuid().IsValid());
	}

	// Case 2: Single asset renamed without redirector -> NewPackage keeps original GUID, OldPackage gets a new GUID
	{
		UPackage* OldPackage = CreatePackage(*(RootPath + TEXT("SingleNoRedirector_Old")));
		PackagesToUnload.AddUnique(OldPackage);
		UCurveFloat* Asset = NewObject<UCurveFloat>(OldPackage, TEXT("SingleNoRedirector_Old"), RF_Public | RF_Standalone);
		const FGuid OriginalGuid = OldPackage->GetPersistentGuid();

		UPackage* NewPackage = RenameAsset(Asset, TEXT("SingleNoRedirector_New"), /*bLeaveRedirector*/ false);
		UTEST_NOT_NULL(TEXT("NewPackage should be valid"), NewPackage);
		UTEST_NOT_EQUAL(TEXT("Single asset without redirector moved to a new package"), NewPackage, OldPackage);
		UTEST_EQUAL(TEXT("NewPackage keeps original PersistentGuid when no redirector is left"), NewPackage->GetPersistentGuid(), OriginalGuid);
		UTEST_NOT_EQUAL(TEXT("OldPackage (empty) receives a new PersistentGuid"), OldPackage->GetPersistentGuid(), OriginalGuid);
	}

	// Case 3: Multi-asset package with redirector -> OldPackage retains its GUID, NewPackage keeps its own new GUID
	{
		UPackage* OldPackage = CreatePackage(*(RootPath + TEXT("MultiAsset_Old")));
		PackagesToUnload.AddUnique(OldPackage);
		UCurveFloat* AssetToMove = NewObject<UCurveFloat>(OldPackage, TEXT("MultiAsset_Moved"), RF_Public | RF_Standalone);
		UCurveFloat* RemainingAsset = NewObject<UCurveFloat>(OldPackage, TEXT("MultiAsset_Remaining"), RF_Public | RF_Standalone);
		(void)RemainingAsset;
		const FGuid OriginalGuid = OldPackage->GetPersistentGuid();

		UPackage* NewPackage = RenameAsset(AssetToMove, TEXT("MultiAsset_New"), /*bLeaveRedirector*/ true);
		UTEST_NOT_NULL(TEXT("NewPackage should be valid"), NewPackage);
		UTEST_NOT_EQUAL(TEXT("Moved asset from multi-asset package moved to a new package"), NewPackage, OldPackage);
		UTEST_EQUAL(TEXT("OldPackage keeps its PersistentGuid when other assets remain"), OldPackage->GetPersistentGuid(), OriginalGuid);
		UTEST_NOT_EQUAL(TEXT("NewPackage does not steal PersistentGuid from multi-asset package"), NewPackage->GetPersistentGuid(), OriginalGuid);
		UTEST_TRUE(TEXT("NewPackage has a valid PersistentGuid"), NewPackage->GetPersistentGuid().IsValid());
	}

	// Case 4: Renaming into an existing non-empty package -> neither package's PersistentGuid is overwritten
	{
		UPackage* OldPackage = CreatePackage(*(RootPath + TEXT("IntoExisting_Old")));
		UPackage* ExistingDestPackage = CreatePackage(*(RootPath + TEXT("IntoExisting_Dest")));
		PackagesToUnload.AddUnique(OldPackage);
		PackagesToUnload.AddUnique(ExistingDestPackage);

		UCurveFloat* AssetToMove = NewObject<UCurveFloat>(OldPackage, TEXT("IntoExisting_Old"), RF_Public | RF_Standalone);
		UCurveFloat* ExistingDestAsset = NewObject<UCurveFloat>(ExistingDestPackage, TEXT("IntoExisting_ExistingAsset"), RF_Public | RF_Standalone);
		(void)ExistingDestAsset;

		const FGuid OldGuid = OldPackage->GetPersistentGuid();
		const FGuid DestGuid = ExistingDestPackage->GetPersistentGuid();
		UTEST_NOT_EQUAL(TEXT("Source and existing destination packages start with distinct GUIDs"), OldGuid, DestGuid);

		UPackage* NewPackage = RenameAssetToPackage(AssetToMove, TEXT("IntoExisting_Dest"), TEXT("IntoExisting_Moved"), /*bLeaveRedirector*/ true);
		UTEST_EQUAL(TEXT("Asset moved into the existing destination package"), NewPackage, ExistingDestPackage);
		UTEST_EQUAL(TEXT("Existing non-empty destination package retains its PersistentGuid"), ExistingDestPackage->GetPersistentGuid(), DestGuid);
		UTEST_EQUAL(TEXT("OldPackage retains its PersistentGuid when destination was not empty"), OldPackage->GetPersistentGuid(), OldGuid);
	}

	// Case 5: Renaming an asset back onto its own redirector (A -> B -> A) -> original GUID is preserved throughout
	{
		UPackage* PackageA = CreatePackage(*(RootPath + TEXT("RoundTrip_A")));
		PackagesToUnload.AddUnique(PackageA);
		UCurveFloat* Asset = NewObject<UCurveFloat>(PackageA, TEXT("RoundTrip_A"), RF_Public | RF_Standalone);
		const FGuid OriginalGuid = PackageA->GetPersistentGuid();

		UPackage* PackageB = RenameAsset(Asset, TEXT("RoundTrip_B"), /*bLeaveRedirector*/ true);
		UTEST_EQUAL(TEXT("PackageB receives original PersistentGuid after A -> B"), PackageB->GetPersistentGuid(), OriginalGuid);
		UTEST_NOT_EQUAL(TEXT("PackageA (redirector) gets a new PersistentGuid after A -> B"), PackageA->GetPersistentGuid(), OriginalGuid);

		UPackage* PackageAAgain = RenameAsset(Asset, TEXT("RoundTrip_A"), /*bLeaveRedirector*/ true);
		UTEST_EQUAL(TEXT("Asset returned to PackageA"), PackageAAgain, PackageA);
		UTEST_EQUAL(TEXT("PackageA recovers original PersistentGuid after B -> A onto compatible redirector"), PackageA->GetPersistentGuid(), OriginalGuid);
		UTEST_NOT_EQUAL(TEXT("PackageB (now redirector) receives a new PersistentGuid after B -> A"), PackageB->GetPersistentGuid(), OriginalGuid);
	}

	return true;
}

#endif // WITH_AUTOMATION_TESTS
