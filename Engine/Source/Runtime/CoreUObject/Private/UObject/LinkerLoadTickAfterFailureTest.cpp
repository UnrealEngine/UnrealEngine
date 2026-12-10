// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "HAL/FileManager.h"
#include "LinkerManager.h"
#include "Misc/FileHelper.h"
#include "Misc/PackagePath.h"
#include "Misc/Paths.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"

namespace UE::LinkerLoad::TickAfterFailureTest
{
	/** Exposes Tick so the test can tick a failed linker again, as code still holding on to it (an import's SourceLinker) does */
	class FTestLinkerLoad : public FLinkerLoad
	{
	public:
		FTestLinkerLoad(UPackage* InParent, const FPackagePath& InPackagePath, uint32 InLoadFlags)
			: FLinkerLoad(InParent, InPackagePath, InLoadFlags)
		{
		}

		bool TickFails()
		{
			return Tick(0.f, false, false, nullptr) == LINKER_Failed;
		}

		bool HasLoader() const
		{
			return GetLoader() != nullptr;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLinkerLoadTickAfterFailureTest,
	"System.Core.Loading.LinkerLoad.TickAfterFailure",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLinkerLoadTickAfterFailureTest::RunTest(const FString& Parameters)
{
	using namespace UE::LinkerLoad::TickAfterFailureTest;

	// Outside of any content folder, so the asset registry never scans the corrupt file even if the test leaves it behind
	const FString Filename = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Tests/LinkerLoadTickAfterFailureTest.uasset"));

	// Bytes that fail the package file tag check
	TArray<uint8> Garbage;
	Garbage.Init(0xCD, 1024);
	if (!TestTrue(TEXT("The corrupt package file should have been written"), FFileHelper::SaveArrayToFile(Garbage, *Filename)))
	{
		return false;
	}

	AddExpectedError(TEXT("The summary for the package"), EAutomationExpectedErrorFlags::Contains, 1);

	UPackage* Package = CreatePackage(TEXT("/Temp/LinkerLoadTickAfterFailureTest"));
	FTestLinkerLoad* Linker = new FTestLinkerLoad(Package, FPackagePath::FromLocalPath(Filename), LOAD_NoVerify);

	TestTrue(TEXT("Ticking the linker of a corrupt package should fail"), Linker->TickFails());
	TestFalse(TEXT("The failed linker should have closed the package file"), Linker->HasLoader());
	TestTrue(TEXT("Ticking the failed linker again should fail"), Linker->TickFails());
	TestFalse(TEXT("Ticking the failed linker again should not reopen the package file"), Linker->HasLoader());

	// Nothing else deletes a failed linker. Delete it now, while the package its Detach clears is still alive, and that package
	// has no other linker it could clear.
	FLinkerManager::Get().RemoveLinker(Linker);
	FLinkerManager::Get().DeleteLinkers();
	IFileManager::Get().Delete(*Filename, false, false, true);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
