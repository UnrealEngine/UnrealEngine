// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "Misc/PackageAccessTracking.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && UE_WITH_PACKAGE_ACCESS_TRACKING

#include "Containers/Set.h"
#include "CoreGlobals.h"
#include "Engine/DataTable.h"
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "Misc/PackageAccessTrackingOps.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/ScopeExit.h"
#include "Templates/RefCounting.h"
#include "UObject/Linker.h"
#include "UObject/LinkerLoad.h"
#include "UObject/ObjectHandleTracking.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectThreadContext.h"

namespace UE::PreloadPackageAccessTrackingTest
{
	/** Detaches the package from its linker and file, and moves it out of its long package name slot. */
	static void DiscardPackage(UPackage* Package)
	{
		ResetLoaders(Package);
		ForEachObjectWithPackage(Package, [](UObject* Object)
			{
				Object->ClearFlags(RF_Public | RF_Standalone);
				Object->MarkAsGarbage();
				return true;
			});
		const FString DiscardedName = FString::Printf(TEXT("/Temp/PreloadPackageAccessTrackingTest_Discarded_%s"), *FGuid::NewGuid().ToString());
		Package->Rename(*DiscardedName, nullptr, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		Package->MarkAsGarbage();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPreloadRecordsReadsOnOwnPackageTest,
	"System.Core.Cooker.PackageAccessTracking.PreloadRecordsReadsOnOwnPackage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPreloadRecordsReadsOnOwnPackageTest::RunTest(const FString& Parameters)
{
	using namespace PackageAccessTracking_Private;
	using namespace UE::PreloadPackageAccessTrackingTest;

	// Not the transient package: the cook's tracker ignores reads recorded on /Engine/Transient.
	const FString TablePackageName = FString::Printf(TEXT("/Temp/PreloadPackageAccessTrackingTest_%s"), *FGuid::NewGuid().ToString());
	const FString Filename = FPackageName::LongPackageNameToFilename(TablePackageName, FPackageName::GetAssetPackageExtension());
	const FName TableName("Table");
	const FName ReferencerPackageName("/Temp/PreloadPackageAccessTrackingTest_Referencer");
	UPackage* LoadedPackage = nullptr;
	ON_SCOPE_EXIT
	{
		if (LoadedPackage)
		{
			DiscardPackage(LoadedPackage);
		}
		IFileManager::Get().Delete(*Filename, false, true, true);
	};

	{
		UPackage* SavedPackage = CreatePackage(*TablePackageName);
		UDataTable* SavedTable = NewObject<UDataTable>(SavedPackage, TableName, RF_Public | RF_Standalone);
		SavedTable->RowStruct = FTableRowBase::StaticStruct();
		SavedPackage->MarkAsFullyLoaded();
		FSavePackageArgs SaveArgs;
		SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
		SaveArgs.SaveFlags = SAVE_NoError;
		const bool bSaved = UPackage::SavePackage(SavedPackage, SavedTable, *Filename, SaveArgs);
		DiscardPackage(SavedPackage);
		if (!TestTrue(TEXT("Saved the table package"), bSaved))
		{
			return false;
		}
	}

	// Stands in for another package's export serialization reaching the table: the table's export is created without
	// being preloaded, then preloaded inside the referencer's scope.
	TSet<FName> RowStructReferencers;
	bool bPreloadedTable = false;
	{
		TRefCountPtr<FUObjectSerializeContext> LoadContext(FUObjectThreadContext::Get().GetSerializeContext());
		BeginLoad(LoadContext);
		LoadedPackage = CreatePackage(*TablePackageName);
		FPackagePath TablePackagePath = FPackagePath::FromPackageNameChecked(TablePackageName);
		TablePackagePath.SetHeaderExtension(EPackageExtension::Asset);
		FLinkerLoad* Linker = FLinkerLoad::CreateLinker(LoadContext, LoadedPackage, TablePackagePath, LOAD_NoVerify);
		if (Linker)
		{
			Linker->LoadAllObjects(false);
			UDataTable* LoadedTable = FindObjectFast<UDataTable>(LoadedPackage, TableName);
			if (LoadedTable && LoadedTable->HasAnyFlags(RF_NeedLoad))
			{
				FPackageAccessRefScope ReferencerScope(ReferencerPackageName, PackageAccessTrackingOps::NAME_Load);
				const UE::CoreUObject::FObjectHandleTrackingCallbackId CallbackId = UE::CoreUObject::AddObjectHandleReadCallback(
					[&RowStructReferencers](const TArrayView<const UObject* const>& ReadObjects)
					{
						const FTrackedData* Accumulated = FPackageAccessRefScope::GetCurrentThreadAccumulatedData();
						if (IsInGameThread() && Accumulated && ReadObjects.Contains(FTableRowBase::StaticStruct()))
						{
							RowStructReferencers.Add(Accumulated->PackageName);
						}
					});
				Linker->Preload(LoadedTable);
				UE::CoreUObject::RemoveObjectHandleReadCallback(CallbackId);
				bPreloadedTable = true;
			}
		}
		EndLoad(LoadContext);
	}

	if (!TestTrue(TEXT("The table export was created from disk and still needed its preload"), bPreloadedTable))
	{
		return false;
	}
	TestTrue(TEXT("The row struct read during the table's preload is recorded on the table's package"),
		RowStructReferencers.Contains(LoadedPackage->GetFName()));
	TestFalse(TEXT("The row struct read during the table's preload is not recorded on the referencer"),
		RowStructReferencers.Contains(ReferencerPackageName));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && UE_WITH_PACKAGE_ACCESS_TRACKING
