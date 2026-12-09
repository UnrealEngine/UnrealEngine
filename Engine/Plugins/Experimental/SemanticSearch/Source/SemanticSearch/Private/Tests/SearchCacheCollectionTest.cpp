// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SearchCacheCollection.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryState.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "HAL/FileManager.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "Async/Async.h"
#include "Async/Future.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "Misc/FileHelper.h"
#include "Misc/DateTime.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace UE::SemanticSearch
{

namespace
{
	TSet<int64> ReadProjectRecordIDs(FAutomationTestBase& Test, const FAssetSearchCache& Cache)
	{
		TSet<int64> IDs;
		Test.TestTrue(TEXT("Enumerate saved records"), Cache.Enumerate([&IDs](const FAssetSearchCacheMetadata& Record)
		{
			IDs.Add(Record.ID);
			return true;
		}));
		return IDs;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSearchCacheAsyncSaveTest,
	"System.SemanticSearch.Cache.AsyncCollectionSave", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSearchCacheAsyncSaveTest::RunTest(const FString& Parameters)
{
	const FString Directory = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};
	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 8;
	FSearchCacheCollection Collection;
	Collection.Create(FString(), Policy);
	TestTrue(TEXT("Open base"), Collection.OpenSplit(Directory / TEXT("Base.cache"), {TEXT("/Game")}, []() { return false; }));
	FSearchCacheSessionPtr Session = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
	Session->Path = Directory / TEXT("Project.cache");
	Session->AddRoots({TEXT("/Island")});
	TestTrue(TEXT("Mount project"), Collection.Mount(Session, []() { return false; }));
	FAssetSearchCacheRecord Record;
	Record.ID = 1;
	Record.AssetPath = TEXT("/Island/AsyncSave.Asset");
	Record.Vector = {0, 0, 128, 63, 0, 0, 0, 64};
	TestTrue(TEXT("Stage project record"), Collection.Put(Record));

	FEvent* Saving = FPlatformProcess::GetSynchEventFromPool(true);
	FEvent* Resume = FPlatformProcess::GetSynchEventFromPool(true);
	FEvent* Updated = FPlatformProcess::GetSynchEventFromPool(true);
	ON_SCOPE_EXIT
	{
		FPlatformProcess::ReturnSynchEventToPool(Saving);
		FPlatformProcess::ReturnSynchEventToPool(Resume);
		FPlatformProcess::ReturnSynchEventToPool(Updated);
	};
	Collection.SaveAsync(Session->Path, [Saving, Resume, Checks = 0]() mutable
	{
		if (++Checks == 2) //-V547 The mutable capture persists across calls; static analysis assumes each call starts at zero.
		{
			Saving->Trigger();
			return !Resume->Wait(10000);
		}
		return false;
	});
	TestTrue(TEXT("Queued save runs independently of the caller"), Saving->Wait(5000));
	TFuture<bool> Update = Async(EAsyncExecution::Thread, [&Collection, Record, Updated]() mutable
	{
		Record.ID = 2;
		const bool bPut = Collection.Put(Record);
		Updated->Trigger();
		return bPut;
	});
	TestTrue(TEXT("Collection updates continue during the save"), Updated->Wait(5000));
	Resume->Trigger();
	TestTrue(TEXT("Concurrent collection update succeeds"), Update.Get());
	Collection.ProcessCompletedSaves(true);
	TestTrue(TEXT("Newer changes remain pending"), Collection.IsDirty());

	Session->bActive = false;
	TestTrue(TEXT("Detach project"), Collection.Detach(Session).IsValid());
	Collection.SaveAsync(Session->Path);
	FSearchCacheSessionPtr Reopened = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
	Reopened->Path = Session->Path;
	Reopened->AddRoots(Session->GetRoots());
	TestTrue(TEXT("Remount waits for the queued close save"), Collection.Mount(Reopened, []() { return false; }));
	Collection.SaveAllAsync();
	Collection.ProcessCompletedSaves(true);
	TestFalse(TEXT("Queued saves persist all changes"), Collection.IsDirty());
	FAssetSearchCache Saved;
	FAssetSearchCachePolicy SavedPolicy;
	TestTrue(TEXT("Reopen saved project"), Saved.Open(Session->Path, SavedPolicy));
	const TSet<int64> IDs = ReadProjectRecordIDs(*this, Saved);
	TestTrue(TEXT("Remount preserves both writes"), IDs.Num() == 2 && IDs.Contains(1) && IDs.Contains(2));

	const FString RetryPath = Directory / TEXT("Retry.cache");
	{
		FSearchCacheCollection Retry;
		Retry.Create(RetryPath, Policy);
		TestTrue(TEXT("Stage failed-save fixture"), Retry.Put(Record));
		IFileManager::Get().MakeDirectory(*RetryPath);
		AddExpectedError(TEXT("Could not save search cache"), EAutomationExpectedErrorFlags::Contains, 1);
		Retry.SaveAllAsync();
		Retry.ProcessCompletedSaves(true);
		TestTrue(TEXT("Failed background save retains pending records"), Retry.IsDirty());
		IFileManager::Get().DeleteDirectory(*RetryPath);
		Retry.SaveAllAsync();
	}
	FAssetSearchCache Retried;
	TestTrue(TEXT("Destruction drains the queued retry"), Retried.Open(RetryPath, SavedPolicy));
	TestTrue(TEXT("Failed-save delta survives retry"), ReadProjectRecordIDs(*this, Retried).Contains(1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSearchCacheReopenFailedSaveTest,
	"System.SemanticSearch.Cache.ReopenFailedSave", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSearchCacheReopenFailedSaveTest::RunTest(const FString& Parameters)
{
	const FString Directory = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};
	const FString Path = Directory / TEXT("Base.cache");
	const auto NeverCancel = []() { return false; };
	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 8;
	FSearchCacheCollection Collection;
	Collection.Create(Path, Policy);
	FAssetSearchCacheRecord Record;
	Record.ID = 1;
	Record.AssetPath = TEXT("/Game/ReopenSaved.Asset");
	Record.Vector = {0, 0, 128, 63, 0, 0, 0, 64};
	TestTrue(TEXT("Stage persisted base record"), Collection.Put(Record));
	Record.ID = 3;
	Record.AssetPath = TEXT("/Game/ReopenDeleted.Asset");
	TestTrue(TEXT("Stage base record to delete"), Collection.Put(Record));
	TestTrue(TEXT("Persist original base"), Collection.SaveAll());
	TestTrue(TEXT("Stage base deletion"), Collection.Remove(3));
	Record.ID = 2;
	Record.AssetPath = TEXT("/Game/ReopenPending.Asset");
	TestTrue(TEXT("Stage unsaved base record"), Collection.Put(Record));
	// A canceled save is not an error, so this also fails if cancellation is reported as a save failure again.
	Collection.SaveAllAsync([]() { return true; });
	TestFalse(TEXT("Canceled reopen retains a canceled queued save"), Collection.OpenSplit(Path, {TEXT("/Game")}, []() { return true; }));
	TestTrue(TEXT("Failed reopen leaves pending changes dirty"), Collection.IsDirty());
	TestTrue(TEXT("Reopen retries the dirty base before replacing it"), Collection.OpenSplit(Path, {TEXT("/Game")}, NeverCancel));

	TSet<int64> CurrentIDs;
	TestTrue(TEXT("Enumerate reopened base"), Collection.Enumerate([&CurrentIDs](const FAssetSearchCacheMetadata& Current)
	{
		CurrentIDs.Add(Current.ID);
		return true;
	}));
	TestTrue(TEXT("Reopened collection preserves original and pending records"), CurrentIDs.Num() == 2 && CurrentIDs.Contains(1) && CurrentIDs.Contains(2));
	FAssetSearchCache Saved;
	FAssetSearchCachePolicy SavedPolicy;
	TestTrue(TEXT("Open base after retry"), Saved.Open(Path, SavedPolicy));
	const TSet<int64> SavedIDs = ReadProjectRecordIDs(*this, Saved);
	TestTrue(TEXT("Reopen persists original and pending records"), SavedIDs.Num() == 2 && SavedIDs.Contains(1) && SavedIDs.Contains(2));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSearchCacheFailureFreshnessTest,
	"System.SemanticSearch.Cache.PermanentFailureFreshness", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSearchCacheFailureFreshnessTest::RunTest(const FString& Parameters)
{
	const FString Suffix = FGuid::NewGuid().ToString();
	const FString Directory = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / Suffix;
	const FName ChangedPackage(*(TEXT("/Game/FailureTests/") + Suffix + TEXT("/Changed")));
	const FName UnchangedPackage(*(TEXT("/Game/FailureTests/") + Suffix + TEXT("/Unchanged")));
	ON_SCOPE_EXIT
	{
		IAssetRegistry::GetChecked().PackageDeleted(CreatePackage(*ChangedPackage.ToString()));
		IAssetRegistry::GetChecked().PackageDeleted(CreatePackage(*UnchangedPackage.ToString()));
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};
	const FIoHash OldHash = FIoHash::HashBuffer("old", 3);
	const FIoHash NewHash = FIoHash::HashBuffer("new", 3);
	const auto SetHash = [](FName PackageName, const FIoHash& Hash)
	{
		FAssetData Asset;
		Asset.PackageName = PackageName;
		Asset.PackagePath = FName(*FPaths::GetPath(PackageName.ToString()));
		Asset.AssetName = FName(*FPaths::GetCleanFilename(PackageName.ToString()));
		Asset.AssetClassPath = UPackage::StaticClass()->GetClassPathName();
		FAssetRegistryState State;
		State.AddAssetData(new FAssetData(Asset));
		State.CreateOrGetAssetPackageData(PackageName)->SetPackageSavedHash(Hash);
		IAssetRegistry::GetChecked().AppendState(State);
	};
	SetHash(ChangedPackage, OldHash);
	SetHash(UnchangedPackage, OldHash);
	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 8;
	const FString Path = Directory / TEXT("Failures.bin");
	FAssetSearchCacheRecord Record;
	Record.PackageHash = OldHash;
	Record.bPermanentFailure = true;
	{
		FAssetSearchCache Seed;
		Seed.Create(Path, Policy);
		Record.ID = 1;
		Record.AssetPath = ChangedPackage.ToString() + TEXT(".Changed");
		TestTrue(TEXT("Seed failure that will become stale"), Seed.Put(Record));
		Record.ID = 2;
		Record.AssetPath = UnchangedPackage.ToString() + TEXT(".Unchanged");
		TestTrue(TEXT("Seed unchanged failure"), Seed.Put(Record));
		TestTrue(TEXT("Save failures"), Seed.Save(Path));
	}
	const auto CheckFailures = [this](const FSearchCacheCollection& Collection, bool bChangedIsCurrent)
	{
		TSet<int64> Failures;
		Collection.AppendPermanentFailures(Failures);
		TestTrue(TEXT("Unchanged asset remains permanently skipped"), Failures.Contains(2));
		TestEqual(TEXT("Changed asset is skipped only for the recorded version"), Failures.Contains(1), bChangedIsCurrent);
	};
	const auto NeverCancel = []() { return false; };
	FSearchCacheCollection Retained;
	FAssetSearchCachePolicy SavedPolicy;
	TestTrue(TEXT("Open current failures before retaining updates"), Retained.Open(Path, SavedPolicy, nullptr));
	CheckFailures(Retained, true);
	Record.ID = 3;
	Record.AssetPath = TEXT("/Game/New.New");
	Record.bPermanentFailure = false;
	Record.Vector.SetNumZeroed(Policy.VectorBytes);
	TestTrue(TEXT("Keep retained cache dirty"), Retained.Put(Record));
	SetHash(ChangedPackage, NewHash);
	FSearchCacheCollection Single;
	TSet<int64> OpenedFailures;
	TestTrue(TEXT("Single-file open succeeds after an offline asset change"), Single.Open(Path, SavedPolicy, &OpenedFailures));
	TestTrue(TEXT("Single-file caller receives only current failures"), OpenedFailures.Num() == 1 && OpenedFailures.Contains(2));
	CheckFailures(Single, false);
	FSearchCacheCollection Split;
	Split.Create(FString(), Policy);
	TestTrue(TEXT("Base opening validates failure versions"), Split.OpenSplit(Path, {TEXT("/Game")}, NeverCancel));
	CheckFailures(Split, false);
	FSearchCacheCollection Projects;
	Projects.Create(Directory / TEXT("EmptyBase.bin"), Policy);
	FSearchCacheSessionPtr Session = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
	Session->Path = Path;
	Session->AddRoots({TEXT("/Game/FailureTests")});
	TestTrue(TEXT("Project mounting validates failure versions"), Projects.Mount(Session, NeverCancel));
	CheckFailures(Projects, false);
	TestTrue(TEXT("Adopt retained unsaved records"), Single.AdoptPending(Retained));
	CheckFailures(Single, false);
	SetHash(ChangedPackage, OldHash);
	FSearchCacheCollection Remount;
	Remount.Create(Directory / TEXT("RemountBase.bin"), Policy);
	TestTrue(TEXT("Mount original project versions"), Remount.Mount(Session, NeverCancel));
	CheckFailures(Remount, true);
	TestTrue(TEXT("Retain detached project cache"), Remount.Detach(Session).IsValid());
	SetHash(ChangedPackage, NewHash);
	FSearchCacheSessionPtr NextSession = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
	NextSession->Path = Path;
	NextSession->AddRoots(Session->GetRoots());
	TestTrue(TEXT("Revalidate failures when reusing a detached cache"), Remount.Mount(NextSession, NeverCancel));
	CheckFailures(Remount, false);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSearchCachePruneTest,
	"System.SemanticSearch.Cache.PruneMissingAssets", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSearchCachePruneTest::RunTest(const FString& Parameters)
{
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	AssetRegistry.SearchAllAssets(true);
	const FString Suffix = FGuid::NewGuid().ToString();
	const FString Directory = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / Suffix;
	const FString TestRootPath = TEXT("/Game/PruneTests");
	const bool bHadTestRootPath = AssetRegistry.PathExists(TestRootPath);
	const FString PackagePath = TestRootPath / Suffix;
	const FName PackageName(*(PackagePath + TEXT("/Present")));
	ON_SCOPE_EXIT
	{
		AssetRegistry.PackageDeleted(CreatePackage(*PackageName.ToString()));
		AssetRegistry.RemovePath(PackagePath);
		TestFalse(TEXT("Teardown removes the synthetic package path"), AssetRegistry.PathExists(PackagePath));
		if (!bHadTestRootPath)
		{
			AssetRegistry.RemovePath(TestRootPath);
		}
		TestEqual(TEXT("Teardown restores the registry test root"), AssetRegistry.PathExists(TestRootPath), bHadTestRootPath);
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};
	FAssetData Present;
	Present.PackageName = PackageName;
	Present.PackagePath = FName(*PackagePath);
	Present.AssetName = FName("Present");
	Present.AssetClassPath = UPackage::StaticClass()->GetClassPathName();
	FAssetRegistryState State;
	State.AddAssetData(new FAssetData(Present));
	AssetRegistry.AppendState(State);

	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 8;
	const FString Path = Directory / TEXT("Base.bin");
	FSearchCacheCollection Collection;
	Collection.Create(Path, Policy);
	FAssetSearchCacheRecord Record;
	Record.Vector.SetNumZeroed(Policy.VectorBytes);
	Record.ID = 1;
	Record.AssetPath = PackageName.ToString() + TEXT(".Present");
	TestTrue(TEXT("Stage registered asset"), Collection.Put(Record));
	Record.ID = 2;
	Record.AssetPath = PackagePath + TEXT("/Deleted.Deleted");
	TestTrue(TEXT("Stage deleted asset"), Collection.Put(Record));
	Record.ID = 3;
	Record.AssetPath = PackagePath + TEXT("/Failed.Failed");
	Record.Vector.Reset();
	Record.bPermanentFailure = true;
	TestTrue(TEXT("Stage deleted failure"), Collection.Put(Record));
	Record.ID = 4;
	Record.AssetPath = TEXT("/UnmountedPrune") + Suffix + TEXT("/Asset.Asset");
	TestTrue(TEXT("Stage asset from an unmounted root"), Collection.Put(Record));
	TestTrue(TEXT("Persist fixture"), Collection.SaveAll());

	TestFalse(TEXT("Cancel pruning before changing records"), Collection.PruneMissingAssets([]() { return true; }));
	TestFalse(TEXT("Canceled prune leaves the file clean"), Collection.IsDirty());
	const uint64 PreviousRevision = Collection.GetContentRevision();
	TestTrue(TEXT("Prune missing records"), Collection.PruneMissingAssets([]() { return false; }));
	TestTrue(TEXT("Pruning invalidates cached membership"), Collection.GetContentRevision() > PreviousRevision);
	TestTrue(TEXT("Pruning stages physical deletions"), Collection.IsDirty());
	TSet<int64> Failures;
	Collection.AppendPermanentFailures(Failures);
	TestFalse(TEXT("Deleted permanent failure is removed"), Failures.Contains(3));
	TestTrue(TEXT("Unmounted failure remains"), Failures.Contains(4));
	TestTrue(TEXT("Save pruned records"), Collection.SaveAll());
	FAssetSearchCache Reopened;
	TestTrue(TEXT("Reopen pruned cache"), Reopened.Open(Path, Policy));
	const TSet<int64> IDs = ReadProjectRecordIDs(*this, Reopened);
	TestTrue(TEXT("Registered and unmounted records survive"), IDs.Num() == 2 && IDs.Contains(1) && IDs.Contains(4));
	int32 Visits = 0;
	TestTrue(TEXT("Repeated save does not rescan the cache"), Collection.PruneMissingAssets([&Visits]() { ++Visits; return false; }));
	TestEqual(TEXT("Pruning is completed once per mount"), Visits, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSearchCacheCollectionInvalidFileTest,
	"System.SemanticSearch.Cache.InvalidFileReset", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSearchCacheCollectionInvalidFileTest::RunTest(const FString& Parameters)
{
	const FString Directory = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const FString Path = Directory / TEXT("Base.bin");
	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 8;
	const auto NeverCancel = []() { return false; };
	FAssetSearchCache Probe;
	FAssetSearchCachePolicy SavedPolicy;
	EAssetSearchCacheOpenResult Result;
	TestFalse(TEXT("Missing file cannot load"), Probe.Open(Path, SavedPolicy, nullptr, NeverCancel, &Result));
	TestTrue(TEXT("Missing file is distinguished from I/O failure"), Result == EAssetSearchCacheOpenResult::NotFound);
	FSearchCacheCollection Collection;
	Collection.Create(FString(), Policy);
	TestTrue(TEXT("Missing base creates a new cache"), Collection.OpenSplit(Path, {TEXT("/Game")}, NeverCancel));
	TestTrue(TEXT("Save new cache"), Collection.SaveAll());
	TArray<uint8> Bytes;
	TestTrue(TEXT("Read valid framing"), FFileHelper::LoadFileToArray(Bytes, *Path));
	Collection.Create(FString(), Policy);
	Bytes[0] ^= 1;
	TestTrue(TEXT("Damage file magic"), FFileHelper::SaveArrayToFile(Bytes, *Path));
	TestFalse(TEXT("Corrupt file cannot load"), Probe.Open(Path, SavedPolicy, nullptr, NeverCancel, &Result));
	TestTrue(TEXT("Invalid framing is distinguished from I/O failure"), Result == EAssetSearchCacheOpenResult::Invalid);
	TestTrue(TEXT("Confirmed corrupt base starts a new cache"), Collection.OpenSplit(Path, {TEXT("/Game")}, NeverCancel));
	TestTrue(TEXT("Save reset cache"), Collection.SaveAll());
	TestTrue(TEXT("Reset cache is readable"), Probe.Open(Path, SavedPolicy, nullptr, NeverCancel, &Result));
	TestTrue(TEXT("Successful open reports success"), Result == EAssetSearchCacheOpenResult::Success);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSearchCacheCollectionTest,
	"System.SemanticSearch.Cache.ProjectFiles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSearchCacheCollectionTest::RunTest(const FString& Parameters)
{
	const FString Directory = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const FString BasePath = Directory / TEXT("Base.cache");
	const FString ProjectPath = Directory / TEXT("Project.cache");
	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 8;
	FAssetSearchCacheRecord Record;
	Record.ID = 1;
	Record.AssetPath = TEXT("/Game/Base.Base");
	Record.Vector = {0, 0, 128, 63, 0, 0, 0, 64};
	{
		FAssetSearchCache Base;
		Base.Create(BasePath, Policy);
		TestTrue(TEXT("Seed base"), Base.Put(Record));
		TestTrue(TEXT("Save base"), Base.Save(BasePath));
		FAssetSearchCache Project;
		Project.Create(ProjectPath, Policy);
		Record.ID = 2;
		Record.AssetPath = TEXT("/Island/Visible.Visible");
		TestTrue(TEXT("Seed project"), Project.Put(Record));
		Record.ID = 3;
		Record.AssetPath = TEXT("/Island/Hidden.Hidden");
		Record.bPermanentFailure = true;
		TestTrue(TEXT("Seed hidden project failure"), Project.Put(Record));
		TestTrue(TEXT("Save project"), Project.Save(ProjectPath));
	}
	FSearchCacheCollection Collection;
	Collection.Create(BasePath, Policy);
	const auto NeverCancel = []() { return false; };
	TestTrue(TEXT("Open existing base"), Collection.OpenSplit(BasePath, {TEXT("/Game"), TEXT("")}, NeverCancel));
	FSearchCacheSessionPtr Project = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
	Project->Path = ProjectPath;
	Project->AddRoots({TEXT("/Island")});
	TestTrue(TEXT("Attach project"), Collection.Mount(Project, NeverCancel));
	TSet<int64> Found;
	Collection.Enumerate([&Found](const FAssetSearchCacheMetadata& Metadata) { Found.Add(Metadata.ID); return true; });
	TestTrue(TEXT("Only known base and current project records are traversed"), Found.Num() == 3 && Found.Contains(1) && Found.Contains(2) && Found.Contains(3));
	TSet<int64> Failures;
	Collection.AppendPermanentFailures(Failures);
	TestTrue(TEXT("Project failures restored from opening scan"), Failures.Num() == 1 && Failures.Contains(3));
	TArray<uint8> BaseBefore;
	FFileHelper::LoadFileToArray(BaseBefore, *BasePath);
	Record.ID = 2;
	Record.AssetPath = TEXT("/Island/Visible.Visible");
	Record.bPermanentFailure = false;
	Record.Vector[0] = 1;
	TestTrue(TEXT("Route project update"), Collection.Put(Record));
	TestTrue(TEXT("Refresh roots in the live project session"), Project->AddRoots({TEXT("/Island"), TEXT("/NewPlugin")}));
	TestTrue(TEXT("Remount keeps pending project updates"), Collection.Mount(Project, NeverCancel));
	TestTrue(TEXT("Existing requests remain active"), Project->bActive.load());
	Record.ID = 4;
	Record.AssetPath = TEXT("/NewPlugin/Asset.Asset");
	TestTrue(TEXT("New plugin records route to the current project"), Collection.Put(Record));
	Record.AssetPath = TEXT("/NewPluginExtra/Asset.Asset");
	TestFalse(TEXT("Refreshed roots still require a boundary"), Collection.Put(Record));
	TestTrue(TEXT("Save independent dirty files"), Collection.SaveAll());
	{
		FAssetSearchCache Saved;
		FAssetSearchCachePolicy SavedPolicy;
		TestTrue(TEXT("Open project after adding a plugin"), Saved.Open(ProjectPath, SavedPolicy));
		TestTrue(TEXT("New plugin is saved in the project file"), ReadProjectRecordIDs(*this, Saved).Contains(4));
	}
	TArray<uint8> BaseAfter;
	FFileHelper::LoadFileToArray(BaseAfter, *BasePath);
	TestTrue(TEXT("Project save leaves base bytes unchanged"), BaseAfter == BaseBefore);
	const FDateTime BaseTime = IFileManager::Get().GetTimeStamp(*BasePath);
	TestTrue(TEXT("Clean save"), Collection.SaveAll());
	TestEqual(TEXT("Clean save leaves timestamp unchanged"), IFileManager::Get().GetTimeStamp(*BasePath), BaseTime);
	Record.ID = 5;
	Record.AssetPath = TEXT("/IslandExtra/Asset.Asset");
	TestFalse(TEXT("Ownership requires a root boundary"), Collection.Put(Record));
	FSearchCacheSessionPtr Reserved = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
	Reserved->Path = BasePath;
	Reserved->AddRoots({TEXT("/Other")});
	TestFalse(TEXT("Base cannot become a project file"), Collection.Mount(Reserved, NeverCancel));
	Project->bActive = false;
	TestTrue(TEXT("An earlier save can finish after close was requested"), Collection.SaveAll());
	TestTrue(TEXT("Queued detach still finds the cache for resident eviction"), Collection.Detach(Project).IsValid());
	Record.ID = 1;
	Record.AssetPath = TEXT("/Game/Base.Base");
	Record.Vector[0] = 2;
	TestTrue(TEXT("Stage unrelated base update before project close"), Collection.Put(Record));
	TestTrue(TEXT("Save closing project only"), Collection.Save(ProjectPath));
	TestTrue(TEXT("Project close keeps unrelated base update pending"), Collection.IsDirty());
	TestEqual(TEXT("Project close leaves base timestamp unchanged"), IFileManager::Get().GetTimeStamp(*BasePath), BaseTime);
	Found.Reset();
	Collection.Enumerate([&Found](const FAssetSearchCacheMetadata& Metadata) { Found.Add(Metadata.ID); return true; });
	TestTrue(TEXT("Only base remains attached"), Found.Num() == 1 && Found.Contains(1));
	FSearchCacheSessionPtr Reopened = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
	Reopened->Path = ProjectPath;
	Reopened->AddRoots(Project->GetRoots());
	TestTrue(TEXT("Reopen project"), Collection.Mount(Reopened, NeverCancel));
	FSearchCacheCollection::FReadCursor Cursor;
	TArray<FAssetSearchCacheRecord> Records;
	bool bUpdatedPayload = false;
	while (!Cursor.bComplete)
	{
		if (!Collection.ReadBatch(Cursor, [](int64 ID) { return ID == 2; }, Records))
		{
			AddError(TEXT("Project payload read failed"));
			break;
		}
		for (const FAssetSearchCacheRecord& Loaded : Records)
		{
			bUpdatedPayload |= Loaded.ID == 2 && Loaded.Vector[0] == 1;
		}
	}
	TestTrue(TEXT("Project update survives reopening"), bUpdatedPayload);
	TestTrue(TEXT("Detach before reducing ownership"), Collection.Detach(Reopened).IsValid());
	FSearchCacheSessionPtr Reduced = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
	Reduced->Path = ProjectPath;
	Reduced->AddRoots({TEXT("/NewPlugin")});
	TestTrue(TEXT("Remount with fewer roots"), Collection.Mount(Reduced, NeverCancel));
	Failures.Reset();
	Collection.AppendPermanentFailures(Failures);
	TestFalse(TEXT("Failures from removed roots are excluded"), Failures.Contains(3));
	Cursor = {};
	bool bFoundRemovedRoot = false;
	while (!Cursor.bComplete)
	{
		if (!Collection.ReadBatch(Cursor, [](int64 ID) { return ID == 2 || ID == 3; }, Records))
		{
			AddError(TEXT("Reduced-root query failed"));
			return false;
		}
		bFoundRemovedRoot |= !Records.IsEmpty();
	}
	TestFalse(TEXT("ID queries exclude removed roots"), bFoundRemovedRoot);
	Cursor = {};
	TArray<FAssetSearchCachePayload> Payloads;
	while (!Cursor.bComplete)
	{
		if (!Collection.ReadPayloadBatch(Cursor, [](int64 ID) { return ID == 2 || ID == 3; }, Payloads))
		{
			AddError(TEXT("Reduced-root hydration failed"));
			return false;
		}
		TestTrue(TEXT("Hydration excludes records from removed roots"), Payloads.IsEmpty());
	}
	Reduced->AddRoots({TEXT("/Island")});
	TestTrue(TEXT("Restore ownership within the current session"), Collection.Mount(Reduced, NeverCancel));
	Failures.Reset();
	Collection.AppendPermanentFailures(Failures);
	TestTrue(TEXT("Restored roots recover remembered failures"), Failures.Contains(3));
	Cursor = {};
	Collection.Reset(Policy);
	Record.ID = 6;
	Record.AssetPath = TEXT("/Game/Rebuilt.Rebuilt");
	TestTrue(TEXT("Rebuild keeps base routing"), Collection.Put(Record));
	Record.ID = 7;
	Record.AssetPath = TEXT("/Island/Rebuilt.Rebuilt");
	TestTrue(TEXT("Rebuild keeps project routing"), Collection.Put(Record));
	Record.AssetPath = TEXT("/UnknownProject/Asset.Asset");
	TestFalse(TEXT("Rebuild keeps unknown ownership excluded"), Collection.Put(Record));
	TestTrue(TEXT("Save rebuilt destinations"), Collection.SaveAll());
	{
		FAssetSearchCache Saved;
		FAssetSearchCachePolicy SavedPolicy;
		TestTrue(TEXT("Open rebuilt base"), Saved.Open(BasePath, SavedPolicy));
		TestTrue(TEXT("Base rebuild stays in base"), ReadProjectRecordIDs(*this, Saved).Contains(6));
		TestFalse(TEXT("Project rebuild does not enter base"), ReadProjectRecordIDs(*this, Saved).Contains(7));
		TestTrue(TEXT("Open rebuilt project"), Saved.Open(ProjectPath, SavedPolicy));
		TestTrue(TEXT("Project rebuild stays in project"), ReadProjectRecordIDs(*this, Saved).Contains(7));
		TestFalse(TEXT("Base rebuild does not enter project"), ReadProjectRecordIDs(*this, Saved).Contains(6));
		TestFalse(TEXT("Explicit rebuild invalidates previous active records"), ReadProjectRecordIDs(*this, Saved).Contains(2));
	}
	Policy.Dimension = 3;
	Policy.VectorBytes = 12;
	Collection.Reset(Policy);
	Record.ID = 8;
	Record.AssetPath = TEXT("/Island/NewProvider.NewProvider");
	Record.Vector.SetNumZeroed(Policy.VectorBytes);
	TestTrue(TEXT("Provider reset keeps project routing"), Collection.Put(Record));
	TestTrue(TEXT("Save new provider policy"), Collection.SaveAll());
	{
		FAssetSearchCache Saved;
		FAssetSearchCachePolicy SavedPolicy;
		TestTrue(TEXT("Open project after provider reset"), Saved.Open(ProjectPath, SavedPolicy));
		TestEqual(TEXT("Provider dimension updated in project file"), SavedPolicy.Dimension, 3);
		TestTrue(TEXT("New provider record stays in project"), ReadProjectRecordIDs(*this, Saved).Contains(8));
		TestTrue(TEXT("Open base after provider reset"), Saved.Open(BasePath, SavedPolicy));
		TestEqual(TEXT("Provider dimension updated in base file"), SavedPolicy.Dimension, 3);
		TestFalse(TEXT("New provider project record excluded from base"), ReadProjectRecordIDs(*this, Saved).Contains(8));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSearchCacheCollectionRemoveFailureTest,
	"System.SemanticSearch.Cache.RemoveCorruptFailure", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSearchCacheCollectionRemoveFailureTest::RunTest(const FString& Parameters)
{
	const FString Directory = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const FString Path = Directory / TEXT("Failures.cache");
	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 8;
	{
		FAssetSearchCache Cache;
		Cache.Create(Path, Policy);
		FAssetSearchCacheRecord Record;
		Record.ID = 1;
		Record.AssetPath = TEXT("/Game/First.First");
		Record.bPermanentFailure = true;
		TestTrue(TEXT("Seed failure to remove"), Cache.Put(Record));
		Record.ID = 2;
		Record.AssetPath = TEXT("/Game/Second.Second");
		TestTrue(TEXT("Seed unrelated failure"), Cache.Put(Record));
		TestTrue(TEXT("Save failures"), Cache.Save(Path));
	}
	TArray<uint8> Bytes;
	constexpr int32 PathOffset = 45 + 21 + sizeof(int32);
	if (!TestTrue(TEXT("Read fixture"), FFileHelper::LoadFileToArray(Bytes, *Path))
		|| !TestTrue(TEXT("Locate first compact path"), Bytes.IsValidIndex(PathOffset) && Bytes[PathOffset] == '/'))
	{
		return false;
	}
	Bytes[PathOffset] = '.';
	TestTrue(TEXT("Damage first record metadata"), FFileHelper::SaveArrayToFile(Bytes, *Path));
	FSearchCacheCollection Collection;
	TSet<int64> Failures;
	TestTrue(TEXT("Open records with intact framing"), Collection.Open(Path, Policy, &Failures));
	TestTrue(TEXT("Unverifiable failure metadata does not block reindexing"), Failures.Num() == 1 && Failures.Contains(2));
	TestTrue(TEXT("Delete damaged record by ID"), Collection.Remove(1));
	Failures.Reset();
	Collection.AppendPermanentFailures(Failures);
	TestTrue(TEXT("Deleted failure cannot be restored before save"), Failures.Num() == 1 && Failures.Contains(2));
	TestTrue(TEXT("Save deletion"), Collection.Save(Path));
	Failures.Reset();
	TestTrue(TEXT("Reopen saved failures"), Collection.Open(Path, Policy, &Failures));
	TestTrue(TEXT("Unrelated failure survives reopening"), Failures.Num() == 1 && Failures.Contains(2));
	TestTrue(TEXT("Delete valid record by ID"), Collection.Remove(2));
	Failures.Reset();
	Collection.AppendPermanentFailures(Failures);
	TestTrue(TEXT("Valid record deletion also clears its failure"), Failures.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSearchCacheCollectionVersionTest,
	"System.SemanticSearch.Cache.ProjectFileVersion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSearchCacheCollectionVersionTest::RunTest(const FString& Parameters)
{
	const FString Directory = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const FString BasePath = Directory / TEXT("SearchIndex.bin");
	const FString ProjectPath = Directory / TEXT("Project/SearchIndex.bin");
	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 8;
	FAssetSearchCacheRecord Record;
	Record.ID = 1;
	Record.AssetPath = TEXT("/Game/Old.Old");
	Record.Vector = {0, 0, 128, 63, 0, 0, 0, 64};
	{
		FAssetSearchCache Cache;
		Cache.Create(BasePath, Policy);
		TestTrue(TEXT("Seed cache"), Cache.Put(Record));
		TestTrue(TEXT("Save cache"), Cache.Save(BasePath));
	}
	TArray<uint8> PreviousVersion;
	if (!FFileHelper::LoadFileToArray(PreviousVersion, *BasePath) || PreviousVersion.Num() <= 4)
	{
		AddError(TEXT("Could not read saved cache header"));
		return false;
	}
	PreviousVersion[4] = 2;
	TestTrue(TEXT("Write previous base version"), FFileHelper::SaveArrayToFile(PreviousVersion, *BasePath));
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(ProjectPath), true);
	TestTrue(TEXT("Write previous project version"), FFileHelper::SaveArrayToFile(PreviousVersion, *ProjectPath));
	FSearchCacheCollection Collection;
	Collection.Create(BasePath, Policy);
	TestFalse(TEXT("Canceled open does not rebuild"), Collection.OpenSplit(BasePath, {TEXT("/Game")}, []() { return true; }));
	TestTrue(TEXT("Unsupported base version starts an empty cache"), Collection.OpenSplit(BasePath, {TEXT("/Game")}, []() { return false; }));
	FSearchCacheSessionPtr Project = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
	Project->Path = ProjectPath;
	Project->AddRoots({TEXT("/Island")});
	TestTrue(TEXT("Unsupported project version starts an empty cache"), Collection.Mount(Project, []() { return false; }));
	TSet<int64> Found;
	TestTrue(TEXT("Enumerate fresh caches"), Collection.Enumerate([&Found](const FAssetSearchCacheMetadata& Metadata) { Found.Add(Metadata.ID); return true; }));
	TestTrue(TEXT("Old records are not imported"), Found.IsEmpty());
	TArray<uint8> BeforeSave;
	FFileHelper::LoadFileToArray(BeforeSave, *BasePath);
	TestTrue(TEXT("Opening leaves old file untouched until save"), BeforeSave == PreviousVersion);
	Record.ID = 2;
	Record.AssetPath = TEXT("/Game/New.New");
	TestTrue(TEXT("Index new base record"), Collection.Put(Record));
	Record.ID = 3;
	Record.AssetPath = TEXT("/Island/New.New");
	TestTrue(TEXT("Index new project record"), Collection.Put(Record));
	TestTrue(TEXT("Save rebuilt files independently"), Collection.SaveAll());
	TestFalse(TEXT("Rebuilt files are clean"), Collection.IsDirty());
	FAssetSearchCache Saved;
	FAssetSearchCachePolicy SavedPolicy;
	TestTrue(TEXT("Reopen base at original path"), Saved.Open(BasePath, SavedPolicy));
	TestTrue(TEXT("Base contains new record"), ReadProjectRecordIDs(*this, Saved).Contains(2));
	TestFalse(TEXT("Base excludes project record"), ReadProjectRecordIDs(*this, Saved).Contains(3));
	TestFalse(TEXT("Base excludes old record"), ReadProjectRecordIDs(*this, Saved).Contains(1));
	TestTrue(TEXT("Reopen project"), Saved.Open(ProjectPath, SavedPolicy));
	TestTrue(TEXT("Project contains new record"), ReadProjectRecordIDs(*this, Saved).Contains(3));
	TestFalse(TEXT("Project excludes base record"), ReadProjectRecordIDs(*this, Saved).Contains(2));
	TestFalse(TEXT("Project excludes old record"), ReadProjectRecordIDs(*this, Saved).Contains(1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSearchCacheCollectionPolicyTest,
	"System.SemanticSearch.Cache.ProjectFilePolicy", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSearchCacheCollectionPolicyTest::RunTest(const FString& Parameters)
{
	const FString Directory = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	FAssetSearchCachePolicy OldPolicy;
	OldPolicy.Dimension = 2;
	OldPolicy.VectorBytes = 8;
	TArray<FAssetSearchCachePolicy> Policies;
	Policies.Init(OldPolicy, 3);
	Policies[0].Dimension = 3;
	Policies[0].VectorBytes = 12;
	Policies[1].IndexType = 1;
	Policies[2].Codebook = {1, 2, 3, 4};
	Policies[2].CodebookHash = FIoHash::HashBuffer(Policies[2].Codebook.GetData(), Policies[2].Codebook.Num());
	for (int32 PolicyIndex = 0; PolicyIndex < Policies.Num(); ++PolicyIndex)
	{
		const FAssetSearchCachePolicy& Policy = Policies[PolicyIndex];
		const FString BasePath = Directory / FString::FromInt(PolicyIndex) / TEXT("Base.bin");
		const FString ProjectPath = Directory / FString::FromInt(PolicyIndex) / TEXT("Project.bin");
		FAssetSearchCacheRecord Record;
		Record.ID = 1;
		Record.AssetPath = TEXT("/Game/Old.Old");
		Record.bPermanentFailure = true;
		{
			FAssetSearchCache Cache;
			Cache.Create(BasePath, OldPolicy);
			TestTrue(TEXT("Seed old permanent failure"), Cache.Put(Record));
			Record.ID = 2;
			Record.bPermanentFailure = false;
			Record.Vector.SetNumZeroed(OldPolicy.VectorBytes);
			TestTrue(TEXT("Seed old vector"), Cache.Put(Record));
			TestTrue(TEXT("Save old base policy"), Cache.Save(BasePath));
			TestTrue(TEXT("Save old project policy"), Cache.Save(ProjectPath));
		}
		TArray<uint8> Original;
		TestTrue(TEXT("Read original base"), FFileHelper::LoadFileToArray(Original, *BasePath));
		FSearchCacheCollection Collection;
		Collection.Create(BasePath, Policy);
		TestFalse(TEXT("Canceled policy rebuild does not replace the base"), Collection.OpenSplit(BasePath, {TEXT("/Game")}, []() { return true; }));
		TestTrue(TEXT("Stale base policy starts an empty split cache"), Collection.OpenSplit(BasePath, {TEXT("/Game")}, []() { return false; }));
		FSearchCacheSessionPtr Project = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
		Project->Path = ProjectPath;
		Project->AddRoots({TEXT("/Island")});
		TestFalse(TEXT("Canceled project mount does not rebuild"), Collection.Mount(Project, []() { return true; }));
		TestTrue(TEXT("Stale project policy starts an empty cache"), Collection.Mount(Project, []() { return false; }));
		TSet<int64> Found;
		TestTrue(TEXT("Enumerate rebuilt caches"), Collection.Enumerate([&Found](const FAssetSearchCacheMetadata& Metadata) { Found.Add(Metadata.ID); return true; }));
		TestTrue(TEXT("Incompatible records are discarded"), Found.IsEmpty());
		Collection.AppendPermanentFailures(Found);
		TestTrue(TEXT("Incompatible permanent failures are discarded"), Found.IsEmpty());
		Record.ID = 3;
		Record.Vector.SetNumZeroed(Policy.VectorBytes);
		Record.AssetPath = TEXT("/Game/New.New");
		TestTrue(TEXT("Base destination survives policy rebuild"), Collection.Put(Record));
		Record.ID = 4;
		Record.AssetPath = TEXT("/Island/New.New");
		TestTrue(TEXT("Project destination survives policy rebuild"), Collection.Put(Record));
		Record.AssetPath = TEXT("/UnknownProject/New.New");
		TestFalse(TEXT("Policy rebuild preserves split ownership"), Collection.Put(Record));
		TestTrue(TEXT("Save rebuilt project independently"), Collection.Save(ProjectPath));
		TArray<uint8> BaseBeforeSave;
		TestTrue(TEXT("Read base before its save"), FFileHelper::LoadFileToArray(BaseBeforeSave, *BasePath));
		TestTrue(TEXT("Rebuild leaves old base file untouched until its save"), BaseBeforeSave == Original);
		TestTrue(TEXT("Save rebuilt base"), Collection.Save(BasePath));
		FAssetSearchCache Saved;
		FAssetSearchCachePolicy SavedPolicy;
		TestTrue(TEXT("Open rebuilt base policy"), Saved.Open(BasePath, SavedPolicy));
		TestTrue(TEXT("Base uses current policy"), Saved.IsCompatible(Policy));
		Found = ReadProjectRecordIDs(*this, Saved);
		TestTrue(TEXT("Base contains only its rebuilt record"), Found.Num() == 1 && Found.Contains(3));
		TestTrue(TEXT("Open rebuilt project policy"), Saved.Open(ProjectPath, SavedPolicy));
		TestTrue(TEXT("Project uses current policy"), Saved.IsCompatible(Policy));
		Found = ReadProjectRecordIDs(*this, Saved);
		TestTrue(TEXT("Project contains only its rebuilt record"), Found.Num() == 1 && Found.Contains(4));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSearchCacheCollectionRetryTest,
	"System.SemanticSearch.Cache.ProjectSaveRetry", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSearchCacheCollectionRetryTest::RunTest(const FString& Parameters)
{
	const FString Directory = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 8;
	FSearchCacheCollection Collection;
	Collection.Create(Directory / TEXT("Base.cache"), Policy);
	FSearchCacheSessionPtr First = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
	First->Path = Directory / TEXT("First.cache");
	First->AddRoots({TEXT("/Island")});
	TestTrue(TEXT("Mount first project"), Collection.Mount(First, []() { return false; }));
	FAssetSearchCacheRecord Record;
	Record.ID = 1;
	Record.AssetPath = TEXT("/Island/Asset.Asset");
	Record.Vector = {0, 0, 128, 63, 0, 0, 0, 64};
	TestTrue(TEXT("Stage project update"), Collection.Put(Record));
	IFileManager::Get().MakeDirectory(*First->Path, true);
	First->bActive = false;
	Collection.Detach(First);
	TestFalse(TEXT("Failed save retains detached delta"), Collection.SaveAll());
	Collection.Reset(Policy);
	FSearchCacheSessionPtr Second = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
	Second->Path = Directory / TEXT("Second.cache");
	Second->AddRoots(First->GetRoots());
	TestTrue(TEXT("Attach different destination with the same root"), Collection.Mount(Second, []() { return false; }));
	Record.ID = 2;
	Record.AssetPath = TEXT("/Island/Second.Second");
	TestTrue(TEXT("Detached failure cannot shadow current owner"), Collection.Put(Record));
	IFileManager::Get().DeleteDirectory(*First->Path);
	TestTrue(TEXT("Retry preserves both project files"), Collection.SaveAll());
	FAssetSearchCache Saved;
	FAssetSearchCachePolicy SavedPolicy;
	TestTrue(TEXT("First file recovered"), Saved.Open(First->Path, SavedPolicy));
	TestTrue(TEXT("First delta retained"), ReadProjectRecordIDs(*this, Saved).Contains(1));
	TestFalse(TEXT("New project did not write into first"), ReadProjectRecordIDs(*this, Saved).Contains(2));
	TestTrue(TEXT("Second file saved"), Saved.Open(Second->Path, SavedPolicy));
	TestTrue(TEXT("Second delta routed independently"), ReadProjectRecordIDs(*this, Saved).Contains(2));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSearchCacheCollectionRemountRetryTest,
	"System.SemanticSearch.Cache.ProjectRemountAfterSaveFailure", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSearchCacheCollectionRemountRetryTest::RunTest(const FString& Parameters)
{
	const FString Directory = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	for (bool bChangePolicy : {false, true})
	{
		const FString ScopeDirectory = Directory / (bChangePolicy ? TEXT("Changed") : TEXT("Compatible"));
		FAssetSearchCachePolicy Policy;
		Policy.Dimension = 2;
		Policy.VectorBytes = 8;
		FSearchCacheCollection Collection;
		Collection.Create(ScopeDirectory / TEXT("Base.cache"), Policy);
		FSearchCacheSessionPtr First = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
		First->Path = ScopeDirectory / TEXT("Project.cache");
		First->AddRoots({TEXT("/Island")});
		TestTrue(TEXT("Mount original project session"), Collection.Mount(First, []() { return false; }));
		FAssetSearchCacheRecord Record;
		Record.ID = 1;
		Record.AssetPath = TEXT("/Island/Asset.Asset");
		Record.Vector.SetNumZeroed(Policy.VectorBytes);
		TestTrue(TEXT("Stage pending vector"), Collection.Put(Record));
		Record.ID = 2;
		Record.AssetPath = TEXT("/Island/Failed.Failed");
		Record.Vector.Reset();
		Record.bPermanentFailure = true;
		TestTrue(TEXT("Stage pending failure"), Collection.Put(Record));
		TestTrue(TEXT("Make project replacement unavailable"), IFileManager::Get().MakeDirectory(*First->Path, true));
		Collection.Detach(First);
		TestFalse(TEXT("Close save fails"), Collection.Save(First->Path));
		if (bChangePolicy)
		{
			Policy.Dimension = 3;
			Policy.VectorBytes = 12;
		}
		Collection.Reset(Policy);
		FSearchCacheSessionPtr Reopened = MakeShared<FSearchCacheSession, ESPMode::ThreadSafe>();
		Reopened->Path = First->Path;
		Reopened->AddRoots(First->GetRoots());
		TestFalse(TEXT("Canceled remount leaves pending cache unchanged"), Collection.Mount(Reopened, []() { return true; }));
		TestTrue(TEXT("Remount succeeds while the save destination remains unavailable"), Collection.Mount(Reopened, []() { return false; }));
		TSet<int64> Found;
		TestTrue(TEXT("Enumerate remounted cache"), Collection.Enumerate([&Found](const FAssetSearchCacheMetadata& Metadata)
		{
			Found.Add(Metadata.ID);
			return true;
		}));
		TestEqual(TEXT("Compatible pending data survives; obsolete policy data is invalidated"), Found.Num(), bChangePolicy ? 0 : 2);
		TSet<int64> Failures;
		Collection.AppendPermanentFailures(Failures);
		TestEqual(TEXT("Only compatible permanent failures survive"), Failures.Contains(2), !bChangePolicy);
		Record.ID = 3;
		Record.AssetPath = TEXT("/Island/New.New");
		Record.bPermanentFailure = false;
		Record.Vector.SetNumZeroed(Policy.VectorBytes);
		TestTrue(TEXT("New results route to the reopened session"), Collection.Put(Record));
		TestTrue(TEXT("Restore save destination"), IFileManager::Get().DeleteDirectory(*First->Path));
		TestTrue(TEXT("Retry saves the current project policy"), Collection.Save(Reopened->Path));
		FAssetSearchCache Saved;
		FAssetSearchCachePolicy SavedPolicy;
		TestTrue(TEXT("Read recovered project cache"), Saved.Open(Reopened->Path, SavedPolicy));
		TestTrue(TEXT("Saved project uses current policy"), Saved.IsCompatible(Policy));
		Found = ReadProjectRecordIDs(*this, Saved);
		TestTrue(TEXT("New results survive the retry"), Found.Contains(3));
		TestEqual(TEXT("Compatible unsaved vector survives the retry"), Found.Contains(1), !bChangePolicy);
	}
	return true;
}

}

#endif
