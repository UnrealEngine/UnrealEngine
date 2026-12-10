// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && WITH_VERSE_VM

#include "Containers/UnrealString.h"
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Tasks/Task.h"
#include "Tests/VerseCellSaveTestObject.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/SavePackageInternal.h"
#include "UObject/UObjectGlobals.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/Inline/VVMWriteBarrierInline.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMUniqueString.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseCellAsyncSaveTest,
	"System.Core.SavePackage.VerseCell.AsyncSave",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/** UPackage::SaveAsync serializes a package without a map on a task worker, which has no Verse context of its own. */
bool FVerseCellAsyncSaveTest::RunTest(const FString& Parameters)
{
	const FString BaseName = FString::Printf(TEXT("VerseCellSaveTest_%s"), *FGuid::NewGuid().ToString());
	UPackage* Package = CreatePackage(*(TEXT("/Temp/") + BaseName));
	UVerseCellSaveTestObject* Object = NewObject<UVerseCellSaveTestObject>(Package, TEXT("Object"), RF_Public | RF_Standalone);
	{
		Verse::FAllocationContext Context = Verse::FAllocationContextPromise{};
		Object->Value.Set(Context, Verse::VValue(Verse::VUniqueString::New(Context, "VerseCellSaveTest")));
	}
	TestFalse(TEXT("The package holds no map, so UPackage::SaveAsync serializes it on a task worker"), Package->ContainsMap());

	const FString SaveFilename = FPaths::Combine(FPaths::AutomationTransientDir(), BaseName + TEXT("_Save.uasset"));
	const FString AsyncFilename = FPaths::Combine(FPaths::AutomationTransientDir(), BaseName + TEXT("_SaveAsync.uasset"));
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Standalone;

	const ESavePackageResult SaveResult = UPackage::Save(Package, Object, *SaveFilename, SaveArgs).Result;
	TestEqual(TEXT("UPackage::Save result"), SaveResult, ESavePackageResult::Success);
	TestFalse(TEXT("UPackage::Save serialized the object off the game thread"), Object->bSavedOffGameThread.load());

	UE::Tasks::TTask<FSavePackageResultStruct> SaveTask = UPackage::SaveAsync(Package, Object, *AsyncFilename, SaveArgs);
	UE::SavePackageUtilities::PumpAsyncSavePipeUntilCompleted(SaveTask);
	TestEqual(TEXT("UPackage::SaveAsync result"), SaveTask.GetResult().Result, ESavePackageResult::Success);
	TestTrue(TEXT("UPackage::SaveAsync serialized the object off the game thread"), Object->bSavedOffGameThread.load());
	TestFalse(TEXT("UPackage::SaveAsync serialized the object on a thread without Verse heap access"), Object->bSavedWithoutVerseHeapAccess.load());

	// The two files differ in the identifiers each save generates, so only their sizes are compared.
	const int64 SaveSize = IFileManager::Get().FileSize(*SaveFilename);
	TestTrue(TEXT("UPackage::Save wrote its file"), SaveSize > 0);
	TestEqual(TEXT("UPackage::SaveAsync wrote a file of the same size as UPackage::Save"), IFileManager::Get().FileSize(*AsyncFilename), SaveSize);

	IFileManager::Get().Delete(*SaveFilename, /*bRequireExists*/ false, /*bEvenReadOnly*/ true, /*bQuiet*/ true);
	IFileManager::Get().Delete(*AsyncFilename, /*bRequireExists*/ false, /*bEvenReadOnly*/ true, /*bQuiet*/ true);
	Object->ClearFlags(RF_Public | RF_Standalone);
	Object->MarkAsGarbage();
	Package->MarkAsGarbage();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && WITH_VERSE_VM
