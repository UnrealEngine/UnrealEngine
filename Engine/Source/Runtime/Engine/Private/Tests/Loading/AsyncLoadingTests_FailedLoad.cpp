// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/Loading/AsyncLoadingTests_Shared.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Templates/RefCounting.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectThreadContext.h"

// Only Windows refuses to delete a file that is still open, elsewhere deleting it would not prove the linker closed it
#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS

namespace UE::LoadingTests::FailedLoad
{
	/** Overwrites the package file with bytes that fail the package file tag check */
	bool CorruptPackageFile(const FString& Filename)
	{
		TArray<uint8> Garbage;
		Garbage.Init(0xCD, 1024);
		return FFileHelper::SaveArrayToFile(Garbage, *Filename);
	}
}

/**
 * A package whose summary fails to load must not keep its file open. The failed linker is dropped by its package without
 * ever being registered with the linker manager, so if it keeps its loader the file stays locked until the process exits
 * and can't be deleted, replaced or resaved.
 */
IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(
	FLoadingTests_FailedLoad_ClosesPackageFile,
	FLoadingTests_ZenLoaderOnly_Base,
	TEXT("System.Engine.Loading.FailedLoad.ClosesPackageFile"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)
bool FLoadingTests_FailedLoad_ClosesPackageFile::RunTest(const FString& Parameters)
{
	using namespace UE::LoadingTests::FailedLoad;

	const IConsoleVariable* AllowDeleteOpenFiles = IConsoleManager::Get().FindConsoleVariable(TEXT("file.allowdeleteopenfiles"));
	if (AllowDeleteOpenFiles && AllowDeleteOpenFiles->GetBool())
	{
		AddInfo(TEXT("Skipped: file.allowdeleteopenfiles opens files with FILE_SHARE_DELETE, they can be deleted while still open"));
		return true;
	}

	// No references between the packages, each one is loaded on its own
	FLoadingTestsScope LoadingTestScope(this, [](FLoadingTestsScope&) {});
	const FString Filename1 = FPackageName::LongPackageNameToFilename(FLoadingTestsScope::PackagePath1, FPackageName::GetAssetPackageExtension());
	const FString Filename2 = FPackageName::LongPackageNameToFilename(FLoadingTestsScope::PackagePath2, FPackageName::GetAssetPackageExtension());
	if (!TestTrue(TEXT("The package files should have been corrupted"), CorruptPackageFile(Filename1) && CorruptPackageFile(Filename2)))
	{
		return false;
	}
	// The error is reported through the LoadErrors message log, which discards a message it has already shown. It only reaches
	// the output log the first time this test runs in a process, so accept it without requiring it.
	AddExpectedError(TEXT("The summary for the package"), EAutomationExpectedErrorFlags::Contains, -1);

	// Through the async loader
	LoadPackage(nullptr, FLoadingTestsScope::PackagePath1, LOAD_None);
	TestNull(TEXT("Loading the corrupt package should fail"), FindObject<UAsyncLoadingTests_Shared>(nullptr, FLoadingTestsScope::ObjectPath1));
	TestTrue(TEXT("The package file should be closed after the async loader failed to load it"), IFileManager::Get().Delete(*Filename1, true, false, true));

	// Through a linker created synchronously
	{
		TRefCountPtr<FUObjectSerializeContext> LoadContext(FUObjectThreadContext::Get().GetSerializeContext());
		BeginLoad(LoadContext);
		FPackagePath PackagePath = FPackagePath::FromPackageNameChecked(FLoadingTestsScope::PackagePath2);
		PackagePath.SetHeaderExtension(EPackageExtension::Asset);
		FLinkerLoad* Linker = FLinkerLoad::CreateLinker(LoadContext, CreatePackage(FLoadingTestsScope::PackagePath2), PackagePath, LOAD_NoVerify);
		EndLoad(LoadContext);
		TestNull(TEXT("Creating a linker for the corrupt package should fail"), Linker);
	}
	TestTrue(TEXT("The package file should be closed after the linker failed to load it"), IFileManager::Get().Delete(*Filename2, true, false, true));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
