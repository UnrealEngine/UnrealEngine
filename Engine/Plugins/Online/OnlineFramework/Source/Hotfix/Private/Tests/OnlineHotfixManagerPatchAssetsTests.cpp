// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OnlineHotfixManager.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Curves/CurveFloat.h"
#include "Engine/StreamableManager.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

namespace OnlineHotfixManagerTests
{
	/** Creates a curve asset named after the short package name, the shape [AssetHotfix] package-path entries resolve against */
	UCurveFloat* CreateCurveAsset(const FString& PackageName, const FString& AssetName, EObjectFlags Flags)
	{
		UPackage* Package = CreatePackage(*PackageName);
		UCurveFloat* Curve = NewObject<UCurveFloat>(Package, *AssetName, Flags);
		Curve->FloatCurve.AddKey(1.0f, 5.0f);
		return Curve;
	}

	void EvictPackageFromMemory(const FString& PackageName)
	{
		if (UPackage* Package = FindObject<UPackage>(nullptr, *PackageName))
		{
			Package->ClearFlags(RF_Standalone);
			ForEachObjectWithPackage(Package, [](UObject* Object) { Object->ClearFlags(RF_Standalone); return true; });

			// GIsInitialLoad must be false or GC does nothing
			TGuardValue<bool> GuardIsInitialLoad(GIsInitialLoad, false);
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHotfixPatchAssetsInMemoryTest, "System.Engine.Online.Hotfix.PatchAssets.InMemorySync", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHotfixPatchAssetsInMemoryTest::RunTest(const FString& Parameters)
{
	const FString PackageName = TEXT("/Temp/HotfixTests/PatchAssetsCurve");
	UCurveFloat* Curve = OnlineHotfixManagerTests::CreateCurveAsset(PackageName, TEXT("PatchAssetsCurve"), RF_Public | RF_Transient);

	// The patch loop only considers entries that pass the long-package-name gate
	TestTrue(TEXT("/Temp package path is a valid long package name"), FPackageName::IsValidLongPackageName(PackageName, true));

	FConfigSection Section;
	Section.Add(FName(TEXT("CurveFloat")), FConfigValue(*(PackageName + TEXT(";RowUpdate;None;1.0;42.0"))));

	UOnlineHotfixManager* Manager = NewObject<UOnlineHotfixManager>(GetTransientPackage());
	Manager->PatchAssetsFromConfigSection(&Section);

	TestEqual(TEXT("Curve value patched synchronously"), Curve->FloatCurve.Eval(1.0f), 42.0f);
	TestTrue(TEXT("Patched asset is pinned in AssetsHotfixedFromIniFiles"), Manager->AssetsHotfixedFromIniFiles.Contains(Curve));
	TestFalse(TEXT("Nothing was deferred to the async pipeline"), Manager->HasPendingAssetPatchesFromIniFiles());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHotfixPatchAssetsAsyncDeferredTest, "System.Engine.Online.Hotfix.PatchAssets.AsyncDeferred", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHotfixPatchAssetsAsyncDeferredTest::RunTest(const FString& Parameters)
{
	const FString PackageName = TEXT("/Engine/FortHotfixTests_PatchAssetsCurve");
	const FString AssetName = TEXT("FortHotfixTests_PatchAssetsCurve");
	const FString ObjectPath = PackageName + TEXT(".") + AssetName;
	const FString FilePath = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());

	// Create and save a curve package, then evict it so the hotfix entry is not in memory
	{
		UCurveFloat* Curve = OnlineHotfixManagerTests::CreateCurveAsset(PackageName, AssetName, RF_Public | RF_Standalone);
		UPackage* Package = Curve->GetOutermost();
		Package->MarkAsFullyLoaded();
		if (!TestTrue(TEXT("Saved the test package to disk"), UPackage::SavePackage(Package, nullptr, *FilePath, FSavePackageArgs())))
		{
			return false;
		}
	}
	OnlineHotfixManagerTests::EvictPackageFromMemory(PackageName);
	if (!TestNull(TEXT("Curve was evicted from memory"), FindObject<UObject>(nullptr, *ObjectPath)))
	{
		IFileManager::Get().Delete(*FilePath);
		return false;
	}

	// Force the async pipeline and run completion delegates without the one-frame delay so WaitUntilComplete covers the handler too
	TGuardValue<bool> ForceAsyncGuard(UOnlineHotfixManager::bForceAsyncAssetPatching, true);
	IConsoleVariable* DelayFramesCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("s.StreamableDelegateDelayFrames"));
	const int32 OriginalDelayFrames = DelayFramesCVar ? DelayFramesCVar->GetInt() : 1;
	if (DelayFramesCVar)
	{
		DelayFramesCVar->Set(0, ECVF_SetByCode);
	}

	FConfigSection Section;
	Section.Add(FName(TEXT("CurveFloat")), FConfigValue(*(PackageName + TEXT(";RowUpdate;None;1.0;42.0"))));

	UOnlineHotfixManager* Manager = NewObject<UOnlineHotfixManager>(GetTransientPackage());
	Manager->PatchAssetsFromConfigSection(&Section);

	TSharedPtr<FStreamableHandle> Handle = Manager->AssetPatchStreamableHandle;
	if (Manager->HasPendingAssetPatchesFromIniFiles())
	{
		// The pass returned with the entry still in flight, so nothing was sync-loaded or patched
		TestTrue(TEXT("Batch handle was issued"), Handle.IsValid());
		TestEqual(TEXT("No asset patched before the async load completed"), Manager->AssetsHotfixedFromIniFiles.Num(), 0);
		if (Handle.IsValid())
		{
			TestEqual(TEXT("Async load completed"), Handle->WaitUntilComplete(30.0f), EAsyncPackageState::Complete);
		}
	}

	UCurveFloat* LoadedCurve = FindObject<UCurveFloat>(nullptr, *ObjectPath);
	if (TestNotNull(TEXT("Curve was loaded by the deferred batch"), LoadedCurve))
	{
		TestEqual(TEXT("Curve value patched by the deferred batch"), LoadedCurve->FloatCurve.Eval(1.0f), 42.0f);
		TestTrue(TEXT("Patched asset is pinned in AssetsHotfixedFromIniFiles"), Manager->AssetsHotfixedFromIniFiles.Contains(LoadedCurve));
	}
	TestFalse(TEXT("No pending patches remain"), Manager->HasPendingAssetPatchesFromIniFiles());

	// Teardown: restore the delegate delay, drop all references, evict the curve, and delete the saved file
	if (DelayFramesCVar)
	{
		DelayFramesCVar->Set(OriginalDelayFrames, ECVF_SetByCode);
	}
	Handle.Reset();
	Manager->CancelPendingAssetPatches();
	Manager->AssetsHotfixedFromIniFiles.Reset();
	OnlineHotfixManagerTests::EvictPackageFromMemory(PackageName);
	IFileManager::Get().Delete(*FilePath);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHotfixPatchAssetsMalformedTest, "System.Engine.Online.Hotfix.PatchAssets.MalformedEntries", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FHotfixPatchAssetsMalformedTest::RunTest(const FString& Parameters)
{
	UOnlineHotfixManager* Manager = NewObject<UOnlineHotfixManager>(GetTransientPackage());

	// Null and empty sections are no-ops
	Manager->PatchAssetsFromConfigSection(nullptr);
	TestEqual(TEXT("Null section patches nothing"), Manager->AssetsHotfixedFromIniFiles.Num(), 0);

	FConfigSection EmptySection;
	Manager->PatchAssetsFromConfigSection(&EmptySection);
	TestEqual(TEXT("Empty section patches nothing"), Manager->AssetsHotfixedFromIniFiles.Num(), 0);

	// Malformed entries must be rejected synchronously even when the async pipeline is forced on
	TGuardValue<bool> ForceAsyncGuard(UOnlineHotfixManager::bForceAsyncAssetPatching, true);

	AddExpectedErrorPlain(TEXT("Invalid patchable asset type"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("Wasn't able to parse the data with semicolon separated values"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("Couldn't find or load asset"), EAutomationExpectedErrorFlags::Contains, 1);

	FConfigSection Section;
	// Unsupported asset class key
	Section.Add(FName(TEXT("Foo")), FConfigValue(TEXT("/Game/Anything;RowUpdate;Row;Col;1.0")));
	// Wrong token count (2 instead of 3 or 5)
	Section.Add(FName(TEXT("DataTable")), FConfigValue(TEXT("/Game/Anything;RowUpdate")));
	// Not a valid long package name, so it can be neither found nor loaded nor deferred
	Section.Add(FName(TEXT("CurveFloat")), FConfigValue(TEXT("NotAPackagePath;RowUpdate;None;1.0;2.0")));

	Manager->PatchAssetsFromConfigSection(&Section);

	TestEqual(TEXT("Nothing was patched"), Manager->AssetsHotfixedFromIniFiles.Num(), 0);
	TestFalse(TEXT("Malformed entries never enter the async pipeline"), Manager->HasPendingAssetPatchesFromIniFiles());

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
