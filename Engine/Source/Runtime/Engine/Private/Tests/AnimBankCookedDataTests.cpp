// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/AnimBank.h"
#include "Animation/AnimBankCompiler.h"
#include "Async/Async.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Serialization/ArchiveSavePackageDataBuffer.h"
#include "Serialization/ObjectWriter.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

// Not EngineFilter: builds the bank's data through the DDC.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAnimBankWorkerCookSaveUnpublishedTest,
	"System.Engine.Animation.AnimBank.WorkerCookSaveWithoutPublishedDataFails",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FAnimBankWorkerCookSaveUnpublishedTest::RunTest(const FString& Parameters)
{
	// Without worker threads the task runs inline on the game thread, where a save is allowed to build.
	if (!FPlatformProcess::SupportsMultithreading() || !FApp::ShouldUseThreadingForPerformance())
	{
		AddInfo(TEXT("Skipped: needs a worker thread."));
		return true;
	}

	UAnimBank* Bank = NewObject<UAnimBank>();
	const ITargetPlatform* TargetPlatform = GetTargetPlatformManagerRef().GetRunningTargetPlatform();
	if (!TestNotNull(TEXT("Bank"), Bank) || !TestNotNull(TEXT("Running target platform"), TargetPlatform))
	{
		return false;
	}

	// An empty mesh is enough for the build to succeed with no bones and no sequences.
	Bank->Asset = NewObject<USkeletalMesh>(Bank);

	// Built on the game thread but never published by IsCachedCookedPlatformDataLoaded. A save that builds off the game
	// thread would hit check(IsInGameThread()) in FAnimBankCompilingManager; with the data already built, a save that
	// ignores publication succeeds instead, and the test fails rather than crashes.
	Bank->BeginCacheForCookedPlatformData(TargetPlatform);
	FAnimBankCompilingManager::Get().FinishCompilation({Bank});
	if (!TestFalse(TEXT("Bank finished compiling on the game thread"), Bank->IsCompiling()))
	{
		return false;
	}

	AddExpectedErrorPlain(TEXT("has no cooked data"), EAutomationExpectedErrorFlags::Contains, 1);
	const bool bSaved = Async(EAsyncExecution::TaskGraph, [Bank, TargetPlatform]()
	{
		TArray<uint8> Bytes;
		FObjectWriter Writer(Bytes);
		Writer.SetIsPersistent(true);
		Writer.SetFilterEditorOnly(true);
		FArchiveSavePackageDataBuffer SavePackageData(TargetPlatform);
		Writer.SetSavePackageData(&SavePackageData);
		Bank->Serialize(Writer);
		return !Writer.IsError();
	}).Get();

	TestFalse(TEXT("A cook save off the game thread fails instead of building data the game thread has not published"), bSaved);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
