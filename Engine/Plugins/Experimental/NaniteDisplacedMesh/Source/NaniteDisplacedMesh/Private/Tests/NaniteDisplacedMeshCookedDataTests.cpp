// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NaniteDisplacedMesh.h"
#include "Async/Async.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Serialization/ArchiveSavePackageDataBuffer.h"
#include "Serialization/MemoryWriter.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::NaniteDisplacedMesh::CookedDataTests
{
	/** Cook-saves Mesh for the running platform on a worker thread, as a multithreaded cook save does. Returns false if the save failed. */
	static bool CookSaveOnWorkerThread(UNaniteDisplacedMesh* Mesh)
	{
		const ITargetPlatform* TargetPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
		return Async(EAsyncExecution::TaskGraph, [Mesh, TargetPlatform]()
		{
			TArray<uint8> Bytes;
			FMemoryWriter Writer(Bytes, /*bIsPersistent*/ true);
			Writer.SetFilterEditorOnly(true);
			FArchiveSavePackageDataBuffer SavePackageData(TargetPlatform);
			Writer.SetSavePackageData(&SavePackageData);
			Mesh->Serialize(Writer);
			return !Writer.IsError();
		}).Get();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNaniteDisplacedMeshWorkerCookSaveUnpublishedTest,
	"System.NaniteDisplacedMesh.WorkerCookSaveWithoutPublishedDataFails",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNaniteDisplacedMeshWorkerCookSaveUnpublishedTest::RunTest(const FString& Parameters)
{
	using namespace UE::NaniteDisplacedMesh::CookedDataTests;
	// Without worker threads the task runs inline on the game thread, where a save is allowed to build.
	if (!FPlatformProcess::SupportsMultithreading() || !FApp::ShouldUseThreadingForPerformance())
	{
		AddInfo(TEXT("Skipped: needs a worker thread."));
		return true;
	}

	UNaniteDisplacedMesh* Mesh = NewObject<UNaniteDisplacedMesh>();

	AddExpectedErrorPlain(TEXT("has no cooked data"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("A cook save off the game thread fails instead of building data the game thread has not published"), CookSaveOnWorkerThread(Mesh));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FNaniteDisplacedMeshClearPlatformUnpublishesTest,
	"System.NaniteDisplacedMesh.ClearingPlatformUnpublishesItsData",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNaniteDisplacedMeshClearPlatformUnpublishesTest::RunTest(const FString& Parameters)
{
	using namespace UE::NaniteDisplacedMesh::CookedDataTests;
	if (!FPlatformProcess::SupportsMultithreading() || !FApp::ShouldUseThreadingForPerformance())
	{
		AddInfo(TEXT("Skipped: needs a worker thread."));
		return true;
	}

	const ITargetPlatform* TargetPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
	UNaniteDisplacedMesh* Mesh = NewObject<UNaniteDisplacedMesh>();
	Mesh->BeginCacheForCookedPlatformData(TargetPlatform);
	Mesh->IsCachedCookedPlatformDataLoaded(TargetPlatform);
	Mesh->ClearCachedCookedPlatformData(TargetPlatform);

	AddExpectedErrorPlain(TEXT("has no cooked data"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("After its platform is cleared, a cook save off the game thread no longer reads the published data"), CookSaveOnWorkerThread(Mesh));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
