// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetSearchCache.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Compare.h"
#include "Async/Future.h"
#include "Async/Async.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "Math/UnrealMathUtility.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformFile.h"
#include "Misc/DateTime.h"
#include "Misc/Guid.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/Archive.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "SearchCacheCollection.h"
#include "TextIndex/BM25Index.h"
#include "VectorIndex/PQVectorIndex.h"

namespace UE::SemanticSearch
{

namespace
{
	bool ReadRecord(
		const FAssetSearchCache& Cache,
		int64 ID,
		FAssetSearchCacheRecord& OutRecord,
		bool bMetadataOnly = false)
	{
		FAssetSearchCache::FReadCursor Cursor;
		TArray<FAssetSearchCacheRecord> Records;
		while (!Cursor.bComplete)
		{
			if (!Cache.ReadBatch(Cursor, [ID](int64 Candidate) { return Candidate == ID; }, Records, bMetadataOnly))
			{
				return false;
			}
			if (!Records.IsEmpty())
			{
				OutRecord = MoveTemp(Records[0]);
				return true;
			}
			if (Cursor.InvalidIDs.Contains(ID))
			{
				return false;
			}
		}
		return false;
	}

	TSet<int64> ReadRecordIDs(FAutomationTestBase& Test, const FAssetSearchCache& Cache)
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetSearchCacheConcurrentSaveTest,
	"System.SemanticSearch.Cache.ConcurrentSave", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAssetSearchCacheConcurrentSaveTest::RunTest(const FString& Parameters)
{
	const FString Path = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString() + TEXT(".cache");
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*Path);
	};
	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 8;
	FAssetSearchCache Cache;
	Cache.Create(Path, Policy);
	FAssetSearchCacheRecord Record;
	Record.ID = 1;
	Record.AssetPath = TEXT("/Game/ConcurrentSave.Asset");
	Record.Vector = {0, 0, 128, 63, 0, 0, 0, 64};
	TestTrue(TEXT("Stage first record"), Cache.Put(Record));
	Record.ID = 2;
	TestTrue(TEXT("Stage record to delete"), Cache.Put(Record));
	TestTrue(TEXT("Persist source file"), Cache.Save(Path));
	Record.ID = 1;
	Record.Vector[0] = 1;
	TestTrue(TEXT("Stage snapshot update"), Cache.Put(Record));

	FEvent* Saving = FPlatformProcess::GetSynchEventFromPool(true);
	FEvent* Resume = FPlatformProcess::GetSynchEventFromPool(true);
	FEvent* Updated = FPlatformProcess::GetSynchEventFromPool(true);
	ON_SCOPE_EXIT
	{
		FPlatformProcess::ReturnSynchEventToPool(Saving);
		FPlatformProcess::ReturnSynchEventToPool(Resume);
		FPlatformProcess::ReturnSynchEventToPool(Updated);
	};
	TFuture<bool> Save = Async(EAsyncExecution::Thread, [&Cache, &Path, Saving, Resume]()
	{
		int32 Checks = 0;
		return Cache.Save(Path, [&Checks, Saving, Resume]()
		{
			if (++Checks == 2)
			{
				Saving->Trigger();
				return !Resume->Wait(10000);
			}
			return false;
		});
	});
	TestTrue(TEXT("Save reaches snapshot write"), Saving->Wait(5000));
	TFuture<bool> Update = Async(EAsyncExecution::Thread, [&Cache, Record, Updated]() mutable
	{
		FAssetSearchCacheRecord Loaded;
		bool bSucceeded = ReadRecord(Cache, 1, Loaded) && Loaded.Vector == Record.Vector;
		Record.Vector[0] = 2;
		bool bPut = Cache.Put(Record);
		bSucceeded &= bPut;
		bSucceeded &= Cache.Remove(2);
		Record.ID = 3;
		bSucceeded &= Cache.Put(Record);
		Updated->Trigger();
		return bSucceeded;
	});
	TestTrue(TEXT("Reads, updates and deletions finish while disk save is paused"), Updated->Wait(5000));
	Resume->Trigger();
	TestTrue(TEXT("Concurrent cache operations succeeded"), Update.Get());
	TestTrue(TEXT("Snapshot save succeeds"), Save.Get());
	TestTrue(TEXT("Later updates remain dirty"), Cache.IsDirty());
	{
		FAssetSearchCache Saved;
		FAssetSearchCachePolicy SavedPolicy;
		TestTrue(TEXT("Open first snapshot"), Saved.Open(Path, SavedPolicy));
		FAssetSearchCacheRecord Loaded;
		TestTrue(TEXT("Snapshot retains its original update"), ReadRecord(Saved, 1, Loaded) && Loaded.Vector[0] == 1);
		const TSet<int64> IDs = ReadRecordIDs(*this, Saved);
		TestTrue(TEXT("Snapshot predates concurrent add and delete"), IDs.Contains(2) && !IDs.Contains(3));
	}
	TestFalse(TEXT("Canceled retry keeps pending updates"), Cache.Save(Path, []() { return true; }));
	TestTrue(TEXT("Canceled retry stays dirty"), Cache.IsDirty());
	TestTrue(TEXT("Save concurrent delta"), Cache.Save(Path));
	TestFalse(TEXT("All updates are now persisted"), Cache.IsDirty());
	FAssetSearchCache Saved;
	FAssetSearchCachePolicy SavedPolicy;
	TestTrue(TEXT("Reopen final cache"), Saved.Open(Path, SavedPolicy));
	FAssetSearchCacheRecord Loaded;
	TestTrue(TEXT("Latest update survives"), ReadRecord(Saved, 1, Loaded) && Loaded.Vector[0] == 2);
	const TSet<int64> IDs = ReadRecordIDs(*this, Saved);
	TestTrue(TEXT("Concurrent add and delete survive"), IDs.Contains(3) && !IDs.Contains(2));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetSearchCacheTest,
	"System.SemanticSearch.Cache.Records", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAssetSearchCacheTest::RunTest(const FString& Parameters)
{
	const FString Path = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString() + TEXT(".cache");
	const FString ExportPath = Path + TEXT(".export");
	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 8;
	FAssetSearchCacheRecord Record;
	Record.ID = 42;
	Record.AssetPath = TEXT("/Game/CacheTest.Asset");
	Record.Vector = {0, 0, 128, 63, 0, 0, 0, 64};
	Record.Text = FBM25Index::BuildDocument(Record.AssetPath, TEXT("blue marker"), {});
	{
		FAssetSearchCache Cache;
		Cache.Create(Path, Policy);
		TestTrue(TEXT("Stage record"), Cache.Put(Record));
		FAssetSearchCacheRecord Loaded;
		TestTrue(TEXT("Read pending update"), ReadRecord(Cache, 42, Loaded));
		TestTrue(TEXT("Exact payload roundtrip"), Loaded.Vector == Record.Vector && Loaded.Text == Record.Text);
		TestFalse(TEXT("Updates do not write the file before save"), IFileManager::Get().FileExists(*Path));
		TestTrue(TEXT("Stream export"), Cache.Save(ExportPath));
		Record.bPermanentFailure = true;
		TestTrue(TEXT("Persist failure with payload"), Cache.Put(Record));
		TestTrue(TEXT("Save pending records"), Cache.Save(Path));
	}

	{
		FAssetSearchCache Cache;
		FAssetSearchCachePolicy LoadedPolicy;
		TSet<int64> PermanentFailures = {777};
		TestTrue(TEXT("Reopen saved records"), Cache.Open(Path, LoadedPolicy, &PermanentFailures));
		TestTrue(TEXT("Framing scan publishes only the saved failures"), PermanentFailures.Num() == 1 && PermanentFailures.Contains(42));
		TestEqual(TEXT("Saved dimension"), LoadedPolicy.Dimension, 2);
		FAssetSearchCacheRecord Loaded;
		TestTrue(TEXT("Saved payload"), ReadRecord(Cache, 42, Loaded) && Loaded.Vector == Record.Vector);
		int32 Visits = 0;
		TestFalse(TEXT("Enumeration cancels on request"), Cache.Enumerate([&Visits](const FAssetSearchCacheMetadata& Metadata)
		{
			++Visits;
			return false;
		}));
		TestEqual(TEXT("One metadata callback"), Visits, 1);
		Record.Vector[0] = 1;
		TestTrue(TEXT("Stage replacement"), Cache.Put(Record));
		TestFalse(TEXT("Cancel replacement before publication"), Cache.Save(Path, []() { return true; }));
		{
			FAssetSearchCache Previous;
			TestTrue(TEXT("Canceled save leaves previous file readable"), Previous.Open(Path, LoadedPolicy));
			TestTrue(TEXT("Canceled save preserves previous payload"), ReadRecord(Previous, 42, Loaded) && Loaded.Vector[0] == 0);
		}
		Record.Vector[0] = 0;
		TestTrue(TEXT("Delete record"), Cache.Remove(42));
		TestFalse(TEXT("Deletion is immediate"), ReadRecordIDs(*this, Cache).Contains(42));
		TestTrue(TEXT("Save deletion"), Cache.Save(Path));
	}
	{
		FAssetSearchCache Cache;
		FAssetSearchCachePolicy LoadedPolicy;
		TestTrue(TEXT("Reopen deletion"), Cache.Open(Path, LoadedPolicy));
		TestEqual(TEXT("Deleted record stays absent"), ReadRecordIDs(*this, Cache).Num(), 0);
		TestTrue(TEXT("Export remains independent"), Cache.Open(ExportPath, LoadedPolicy));
		FAssetSearchCacheRecord Loaded;
		TestTrue(TEXT("Export preserves original payload"), ReadRecord(Cache, 42, Loaded) && Loaded.Vector == Record.Vector);
	}
	{
		TArray<uint8> Bytes;
		if (!TestTrue(TEXT("Read format fixture"), FFileHelper::LoadFileToArray(Bytes, *ExportPath) && Bytes.Num() > 4))
		{
			return false;
		}
		TestEqual(TEXT("Current cache format is version 3"), Bytes[4], uint8(3));
		const FString InvalidPath = Path + TEXT(".invalid");
		FAssetSearchCache Invalid;
		FAssetSearchCachePolicy LoadedPolicy;
		Bytes[4] = 2;
		FFileHelper::SaveArrayToFile(Bytes, *InvalidPath);
		TestFalse(TEXT("Version 2 is rejected"), Invalid.Open(InvalidPath, LoadedPolicy));
		Bytes[4] = 5;
		FFileHelper::SaveArrayToFile(Bytes, *InvalidPath);
		TestFalse(TEXT("Version 5 is rejected"), Invalid.Open(InvalidPath, LoadedPolicy));
		Bytes[4] = 4;
		FFileHelper::SaveArrayToFile(Bytes, *InvalidPath);
		TestFalse(TEXT("Version 4 is rejected"), Invalid.Open(InvalidPath, LoadedPolicy));
		Bytes[4] = 3;
		Bytes.Last() ^= 1;
		FFileHelper::SaveArrayToFile(Bytes, *InvalidPath);
		TestTrue(TEXT("Corrupt payload does not require eager loading"), Invalid.Open(InvalidPath, LoadedPolicy));
		FAssetSearchCacheRecord Loaded;
		TestFalse(TEXT("Record checksum rejects payload corruption"), ReadRecord(Invalid, 42, Loaded));
		const FString FailurePath = Path + TEXT(".failurecrc");
		{
			FAssetSearchCache FailureCache;
			FailureCache.Create(FailurePath, Policy);
			TestTrue(TEXT("Seed permanent failure checksum fixture"), FailureCache.Put(Record));
			TestTrue(TEXT("Save permanent failure checksum fixture"), FailureCache.Save(FailurePath));
		}
		if (!TestTrue(TEXT("Read permanent failure checksum fixture"), FFileHelper::LoadFileToArray(Bytes, *FailurePath) && !Bytes.IsEmpty()))
		{
			return false;
		}
		Bytes.Last() ^= 1;
		TestTrue(TEXT("Damage permanent failure checksum"), FFileHelper::SaveArrayToFile(Bytes, *FailurePath));
		TSet<int64> Failures;
		TestTrue(TEXT("Open validates selected failure records"), Invalid.Open(FailurePath, LoadedPolicy, &Failures));
		TestTrue(TEXT("Damaged failure cannot suppress indexing"), Failures.IsEmpty());
	}
	// Repeated changes to one ID retain only its most recent payload until save.
	{
		FAssetSearchCache Cache;
		Policy.Dimension = 32768;
		Policy.VectorBytes = Policy.Dimension * sizeof(float);
		Record.Vector.SetNumZeroed(Policy.VectorBytes);
		Cache.Create(Path, Policy);
		for (int32 Iteration = 0; Iteration < 520; ++Iteration)
		{
			FMemory::Memcpy(Record.Vector.GetData(), &Iteration, sizeof(Iteration));
			if (!Cache.Put(Record))
			{
				AddError(TEXT("Updating fixture failed"));
				return false;
			}
		}
		TestTrue(TEXT("Save repeated replacements"), Cache.Save(Path));
		FAssetSearchCacheRecord Loaded;
		TestTrue(TEXT("Saved payload is the final replacement"), ReadRecord(Cache, 42, Loaded) && Loaded.Vector == Record.Vector);
		TestEqual(TEXT("One live record after save"), ReadRecordIDs(*this, Cache).Num(), 1);
	}
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *(Path + TEXT("*")), true, false);
	for (const FString& File : Files)
	{
		IFileManager::Get().Delete(*(FPaths::GetPath(Path) / File));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetSearchCacheFailedReplacementTest,
	"System.SemanticSearch.Cache.FailedReplacement", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAssetSearchCacheFailedReplacementTest::RunTest(const FString& Parameters)
{
	const FString Path = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString() + TEXT(".cache");
	const FString ExportPath = Path + TEXT(".export");
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*Path);
		IFileManager::Get().Delete(*ExportPath);
	};
	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 8;
	FAssetSearchCache Cache;
	Cache.Create(Path, Policy);
	FAssetSearchCacheRecord Record;
	Record.ID = 1;
	Record.AssetPath = TEXT("/Game/Retained.Asset");
	Record.Vector = {0, 0, 128, 63, 0, 0, 0, 64};
	TestTrue(TEXT("Stage unchanged record"), Cache.Put(Record));
	Record.ID = 2;
	Record.AssetPath = TEXT("/Game/Updated.Asset");
	TestTrue(TEXT("Stage original record"), Cache.Put(Record));
	TestTrue(TEXT("Save original records"), Cache.Save(Path));
	TestTrue(TEXT("Save original export"), Cache.Save(ExportPath));
	Record.Vector[0] = 1;
	TestTrue(TEXT("Stage replacement"), Cache.Put(Record));
	Record.ID = 3;
	Record.AssetPath = TEXT("/Game/Added.Asset");
	TestTrue(TEXT("Stage new record"), Cache.Put(Record));

	const TArray<FString> Destinations = {Path, ExportPath};
	for (const FString& Destination : Destinations)
	{
		TArray<uint8> Before;
		TestTrue(TEXT("Read destination before failed save"), FFileHelper::LoadFileToArray(Before, *Destination));
		bool bRemovedSnapshot = false;
		TestFalse(TEXT("Unavailable replacement fails save"), Cache.Save(Destination, [&Destination, &bRemovedSnapshot]()
		{
			TArray<FString> TemporaryFiles;
			IFileManager::Get().FindFiles(TemporaryFiles, *(Destination + TEXT(".*.tmp")), true, false);
			for (const FString& Name : TemporaryFiles)
			{
				bRemovedSnapshot |= IFileManager::Get().Delete(*(FPaths::GetPath(Destination) / Name), true, false, true);
			}
			return false;
		}));
		TestTrue(TEXT("Replacement failure was injected"), bRemovedSnapshot);
		TestTrue(TEXT("Failed save retains dirty state"), Cache.IsDirty());
		TArray<uint8> After;
		TestTrue(TEXT("Destination survives failed save"), FFileHelper::LoadFileToArray(After, *Destination));
		TestTrue(TEXT("Failed save preserves exact persisted bytes"), Before == After);
		FAssetSearchCacheRecord Loaded;
		TestTrue(TEXT("Unchanged record remains available"), ReadRecord(Cache, 1, Loaded) && Loaded.Vector[0] == 0);
		FAssetSearchCache Previous;
		FAssetSearchCachePolicy LoadedPolicy;
		TestTrue(TEXT("Previous snapshot still opens"), Previous.Open(Destination, LoadedPolicy));
		TestTrue(TEXT("Previous snapshot retains unchanged record"), ReadRecord(Previous, 1, Loaded) && Loaded.Vector[0] == 0);
		TestTrue(TEXT("Failed save does not publish replacement"), ReadRecord(Previous, 2, Loaded) && Loaded.Vector[0] == 0);
		TestFalse(TEXT("Failed save does not publish new record"), ReadRecordIDs(*this, Previous).Contains(3));
	}
	TestTrue(TEXT("Export retry succeeds"), Cache.Save(ExportPath));
	TestTrue(TEXT("Export retry retains source dirty state"), Cache.IsDirty());
	TestTrue(TEXT("Same-path retry succeeds"), Cache.Save(Path));
	TestFalse(TEXT("Successful retry clears dirty state"), Cache.IsDirty());
	FAssetSearchCachePolicy LoadedPolicy;
	TestTrue(TEXT("Committed snapshot reopens"), Cache.Open(Path, LoadedPolicy));
	FAssetSearchCacheRecord Loaded;
	TestTrue(TEXT("Retry preserves unchanged record"), ReadRecord(Cache, 1, Loaded) && Loaded.Vector[0] == 0);
	TestTrue(TEXT("Retry persists replacement"), ReadRecord(Cache, 2, Loaded) && Loaded.Vector[0] == 1);
	TestTrue(TEXT("Retry persists new record"), ReadRecord(Cache, 3, Loaded) && Loaded.Vector[0] == 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetSearchCacheSequentialTest,
	"System.SemanticSearch.Cache.SequentialRecords", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAssetSearchCacheSequentialTest::RunTest(const FString& Parameters)
{
	const FString Path = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString() + TEXT(".bin");
	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 8;
	constexpr int32 RecordCount = 513;
	FAssetSearchCacheRecord Record;
	Record.AssetPath = TEXT("/Game/Sequential.Asset");
	Record.Vector = {0, 0, 128, 63, 0, 0, 0, 64};
	{
		FAssetSearchCache Cache;
		Cache.Create(Path, Policy);
		for (int32 Index = RecordCount - 1; Index >= 0; --Index)
		{
			Record.ID = 2 * Index + 2;
			Record.bPermanentFailure = Index % 7 == 0;
			if (!Cache.Put(Record))
			{
				AddError(TEXT("Cannot populate sequential fixture"));
				return false;
			}
		}
		TestTrue(TEXT("Save sequential fixture"), Cache.Save(Path));
		TSet<int64> PermanentFailures;
		TestTrue(TEXT("Reopen sequential fixture"), Cache.Open(Path, Policy, &PermanentFailures));
		TestFalse(TEXT("Missing low ID"), ReadRecordIDs(*this, Cache).Contains(0));
		TestFalse(TEXT("Missing high ID"), ReadRecordIDs(*this, Cache).Contains(MAX_int64));
		TestEqual(TEXT("Failures are preserved"), PermanentFailures.Num(), (RecordCount + 6) / 7);

		FAssetSearchCache::FReadCursor Cursor;
		TArray<FAssetSearchCachePayload> Batch;
		TSet<int64> Seen;
		TestTrue(TEXT("Read first bounded batch"), Cache.ReadPayloadBatch(Cursor, [](int64) { return true; }, Batch));
		TestFalse(TEXT("One batch does not read the whole file"), Cursor.bComplete);
		for (const FAssetSearchCachePayload& Loaded : Batch)
		{
			Seen.Add(Loaded.ID);
		}
		Record.ID = 2;
		Record.AssetPath = TEXT("/Game/Sequential/MuchLongerPath.Asset");
		TestTrue(TEXT("Change offsets behind active cursor"), Cache.Put(Record));
		TestTrue(TEXT("Remove future record"), Cache.Remove(1024));
		Record.ID = 1027;
		TestTrue(TEXT("Insert future record"), Cache.Put(Record));
		TestTrue(TEXT("Publish while cursor is suspended"), Cache.Save(Path));
		for (const FAssetSearchCachePayload& Loaded : Batch)
		{
			TestTrue(TEXT("Suspended views survive a cache update and file replacement"), Algo::Compare(Loaded.Vector, Record.Vector));
		}
		while (!Cursor.bComplete)
		{
			if (!Cache.ReadPayloadBatch(Cursor, [](int64) { return true; }, Batch))
			{
				AddError(TEXT("Cannot continue sequential traversal"));
				return false;
			}
			for (const FAssetSearchCachePayload& Loaded : Batch)
			{
				TestFalse(TEXT("Cursor never repeats an ID after save"), Seen.Contains(Loaded.ID));
				TestTrue(TEXT("Payload remains exact"), Algo::Compare(Loaded.Vector, Record.Vector));
				Seen.Add(Loaded.ID);
			}
		}
		TestEqual(TEXT("Every surviving record was visited"), Seen.Num(), RecordCount);
		TestFalse(TEXT("Deletion observed after save"), Seen.Contains(1024));
		TestTrue(TEXT("New record observed after save"), Seen.Contains(1027));
		TestFalse(TEXT("Cancel metadata enumeration"), Cache.Enumerate([](const FAssetSearchCacheMetadata&) { return false; }));
		TestTrue(TEXT("Reopen changed sequence"), Cache.Open(Path, Policy));
		TestEqual(TEXT("Count survives replacement"), ReadRecordIDs(*this, Cache).Num(), RecordCount);
		TestEqual(TEXT("Resident capacity stays within the selection"), Cache.GetSelectedCapacity(10), 10);
		TestEqual(TEXT("Uncached selection IDs do not reserve beyond the cache"), Cache.GetSelectedCapacity(RecordCount * 100), RecordCount);
	}
	// Corrupt the last record: an unrelated selected record must still load successfully.
	{
		TArray<uint8> Bytes;
		if (!TestTrue(TEXT("Read selective validation fixture"), FFileHelper::LoadFileToArray(Bytes, *Path) && !Bytes.IsEmpty()))
		{
			return false;
		}
		Bytes.Last() ^= 1;
		TestTrue(TEXT("Corrupt one payload checksum"), FFileHelper::SaveArrayToFile(Bytes, *Path));
		FAssetSearchCache Cache;
		TestTrue(TEXT("Open defers payload validation"), Cache.Open(Path, Policy));
		FAssetSearchCache::FReadCursor Cursor;
		TArray<FAssetSearchCachePayload> Batch;
		int32 Selected = 0;
		while (!Cursor.bComplete)
		{
			TestTrue(TEXT("Selective scan skips damaged hidden payload"), Cache.ReadPayloadBatch(Cursor, [](int64 ID) { return ID == 2; }, Batch));
			Selected += Batch.Num();
			TestTrue(TEXT("Hidden payload was not validated"), Cursor.InvalidIDs.IsEmpty());
		}
		TestEqual(TEXT("Selected record loaded"), Selected, 1);
		Cursor = FAssetSearchCache::FReadCursor();
		int32 CorruptCount = 0;
		while (!Cursor.bComplete)
		{
			TestTrue(TEXT("Corruption does not prevent traversal"), Cache.ReadPayloadBatch(Cursor, [](int64 ID) { return ID == 1027; }, Batch));
			CorruptCount += Cursor.InvalidIDs.Num();
			TestTrue(TEXT("Corrupt payload never escapes validation"), Batch.IsEmpty());
		}
		TestEqual(TEXT("Selected corrupt record identified"), CorruptCount, 1);
	}
	IFileManager::Get().Delete(*Path);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetSearchCacheDirtyTest,
	"System.SemanticSearch.Cache.DirtySave", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAssetSearchCacheDirtyTest::RunTest(const FString& Parameters)
{
	const FString Path = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString() + TEXT(".bin");
	const FString ExportPath = Path + TEXT(".export");
	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 8;
	{
		FAssetSearchCache Cache;
		Cache.Create(Path, Policy);
		TestTrue(TEXT("Empty new cache needs its first save"), Cache.IsDirty());
		TestTrue(TEXT("Save empty cache"), Cache.Save(Path));
		TestFalse(TEXT("Successful save clears dirty state"), Cache.IsDirty());
		FAssetSearchCacheRecord Record;
		Record.AssetPath = TEXT("/Game/Dirty.Asset");
		Record.Vector = {0, 0, 128, 63, 0, 0, 0, 64};
		for (int32 ID = 0; ID < 4097; ++ID)
		{
			Record.ID = ID;
			if (!Cache.Put(Record))
			{
				AddError(TEXT("Cannot stage dirty fixture"));
				return false;
			}
		}
		FAssetSearchCache Previous;
		TestTrue(TEXT("Open backing file before save"), Previous.Open(Path, Policy));
		TestEqual(TEXT("4096 small updates no longer force a full rewrite"), ReadRecordIDs(*this, Previous).Num(), 0);
		Previous.Create(FString(), Policy);
		TestTrue(TEXT("Pending changes are dirty"), Cache.IsDirty());
		TestFalse(TEXT("Cancelled save fails"), Cache.Save(Path, []() { return true; }));
		TestTrue(TEXT("Cancelled save retains dirty state"), Cache.IsDirty());
		TestTrue(TEXT("Export updated snapshot"), Cache.Save(ExportPath));
		TestTrue(TEXT("Export does not clear source dirty state"), Cache.IsDirty());
		TestTrue(TEXT("Retry save succeeds"), Cache.Save(Path));
		TestFalse(TEXT("Committed changes are clean"), Cache.IsDirty());
		const FDateTime Timestamp(2001, 1, 1);
		IFileManager::Get().SetTimeStamp(*Path, Timestamp);
		FAssetSearchCacheRecord Loaded;
		TestTrue(TEXT("Read does not dirty the index"), ReadRecord(Cache, 4096, Loaded) && !Cache.IsDirty());
		int32 SaveWork = 0;
		TestTrue(TEXT("Clean save succeeds immediately"), Cache.Save(Path, [&SaveWork]() { ++SaveWork; return false; }));
		TestEqual(TEXT("Clean save performs no traversal"), SaveWork, 0);
		TestTrue(TEXT("Clean save never rewrites the file"), IFileManager::Get().GetTimeStamp(*Path) == Timestamp);
		TestTrue(TEXT("Remove marks dirty"), Cache.Remove(4096) && Cache.IsDirty());
		TestTrue(TEXT("Save deletion"), Cache.Save(Path));
		TestFalse(TEXT("Deletion commit clears dirty state"), Cache.IsDirty());
		TestTrue(TEXT("Reopen is clean"), Cache.Open(Path, Policy) && !Cache.IsDirty());
		TestFalse(TEXT("Deletion persisted"), ReadRecordIDs(*this, Cache).Contains(4096));
	}
	IFileManager::Get().Delete(*Path);
	IFileManager::Get().Delete(*ExportPath);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetSearchCacheReplacementTest,
	"System.SemanticSearch.Cache.ReplacementRecovery", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAssetSearchCacheReplacementTest::RunTest(const FString& Parameters)
{
	const FString Directory = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString();
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Directory, false, true);
	};
	const FString Path = Directory / TEXT("Index.bin");
	const FString BackupPath = Path + TEXT(".bak");
	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 8;
	FAssetSearchCache Cache;
	Cache.Create(Path, Policy);
	FAssetSearchCacheRecord Record;
	Record.ID = 1;
	Record.AssetPath = TEXT("/Game/Replacement.Asset");
	Record.Vector.SetNumZeroed(Policy.VectorBytes);
	TestTrue(TEXT("Stage original"), Cache.Put(Record));
	TestTrue(TEXT("Save original"), Cache.Save(Path));
	TArray<uint8> OriginalBytes;
	TestTrue(TEXT("Read original file"), FFileHelper::LoadFileToArray(OriginalBytes, *Path));

	Record.Vector[0] = 1;
	TestTrue(TEXT("Stage replacement"), Cache.Put(Record));
	TestTrue(TEXT("Block backup creation"), IFileManager::Get().MakeDirectory(*BackupPath));
	TestFalse(TEXT("Backup failure prevents replacement"), Cache.Save(Path));
	TArray<uint8> AfterFailure;
	TestTrue(TEXT("Backup failure preserves the original bytes"),
		FFileHelper::LoadFileToArray(AfterFailure, *Path) && AfterFailure == OriginalBytes);
	TestTrue(TEXT("Backup failure retains pending changes"), Cache.IsDirty());
	TestTrue(TEXT("Unblock backup creation"), IFileManager::Get().DeleteDirectory(*BackupPath));
	TestTrue(TEXT("Retry publishes replacement"), Cache.Save(Path));
	TestFalse(TEXT("Successful publication clears pending changes"), Cache.IsDirty());
	FAssetSearchCacheRecord Loaded;
	TestTrue(TEXT("Writer reads the published replacement"), ReadRecord(Cache, 1, Loaded) && Loaded.Vector[0] == 1);

	Cache.Create(FString(), Policy);
	TestTrue(TEXT("Simulate interrupted backup cleanup"), FFileHelper::SaveArrayToFile(OriginalBytes, *BackupPath));
	TestTrue(TEXT("Open published cache with stale backup"), Cache.Open(Path, Policy));
	TestTrue(TEXT("Published cache takes precedence over stale backup"), ReadRecord(Cache, 1, Loaded) && Loaded.Vector[0] == 1);
	Record.Vector[0] = 2;
	TestTrue(TEXT("Stage another replacement"), Cache.Put(Record));
	TestTrue(TEXT("Save removes stale backup before replacing"), Cache.Save(Path));
	TestFalse(TEXT("Successful save cleans backup"), IFileManager::Get().FileExists(*BackupPath));

	Cache.Create(FString(), Policy);
	TestTrue(TEXT("Simulate interruption between publication moves"),
		IFileManager::Get().Move(*BackupPath, *Path, false, false, false, true));
	TestFalse(TEXT("Interrupted publication has no primary file"), IFileManager::Get().FileExists(*Path));
	TestTrue(TEXT("Block backup recovery"), IFileManager::Get().MakeDirectory(*Path));
	EAssetSearchCacheOpenResult Result;
	TestFalse(TEXT("Blocked recovery fails open"), Cache.Open(Path, Policy, nullptr, []() { return false; }, &Result));
	TestTrue(TEXT("Blocked recovery is retryable"), Result == EAssetSearchCacheOpenResult::ReadError);
	TestTrue(TEXT("Blocked recovery preserves backup"), IFileManager::Get().FileExists(*BackupPath));
	TestTrue(TEXT("Unblock backup recovery"), IFileManager::Get().DeleteDirectory(*Path));
	TestTrue(TEXT("Open recovers interrupted publication"), Cache.Open(Path, Policy));
	TestTrue(TEXT("Recovered cache retains the last committed record"), ReadRecord(Cache, 1, Loaded) && Loaded.Vector[0] == 2);
	TestTrue(TEXT("Recovery restores primary file"), IFileManager::Get().FileExists(*Path));
	TestFalse(TEXT("Recovery consumes backup"), IFileManager::Get().FileExists(*BackupPath));
	Record.Vector[0] = 3;
	TestTrue(TEXT("Stage after recovery"), Cache.Put(Record));
	TestTrue(TEXT("Save after recovery"), Cache.Save(Path));
	TestTrue(TEXT("Reopen after recovery"), Cache.Open(Path, Policy));
	TestTrue(TEXT("Recovered cache accepts later updates"), ReadRecord(Cache, 1, Loaded) && Loaded.Vector[0] == 3);
	TArray<FString> RemainingTemporaryFiles;
	IFileManager::Get().FindFiles(RemainingTemporaryFiles, *(Path + TEXT(".*.tmp")), true, false);
	TestTrue(TEXT("Temporary files are cleaned after failure and success"), RemainingTemporaryFiles.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetSearchCachePQTest,
	"System.SemanticSearch.Cache.QuantizedRecords", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAssetSearchCachePQTest::RunTest(const FString& Parameters)
{
	FPQVectorIndex Index(4, 2, 2);
	TArray<float> Training;
	for (int32 Sample = 0; Sample < 256; ++Sample)
	{
		Training.Append({float(Sample % 7), float(Sample % 11), float(Sample % 13), float(Sample % 17)});
	}
	Index.Train(Training, 256);
	FAssetSearchCachePolicy Policy;
	Policy.IndexType = 1;
	Policy.Dimension = 4;
	Policy.VectorBytes = Index.GetCodeSize();
	Policy.Codebook = Index.SerializeCodebook();
	Policy.CodebookHash = Index.GetCodebookHash();
	const FString PQPath = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString() + TEXT(".pq");
	FAssetSearchCache Cache;
	Cache.Create(FString(), Policy);
	FAssetSearchCacheRecord Record;
	Record.ID = 7;
	Record.AssetPath = TEXT("/Game/PQ.Asset");
	Record.Vector = Index.Quantize(TArray<float>{1.0f, 2.0f, 3.0f, 4.0f}, 1);
	TestTrue(TEXT("Store PQ codes"), Cache.Put(Record));
	TestTrue(TEXT("Save PQ policy and payload"), Cache.Save(PQPath));
	FAssetSearchCachePolicy LoadedPolicy;
	TestTrue(TEXT("Open saved PQ cache"), Cache.Open(PQPath, LoadedPolicy));
	TestTrue(TEXT("Codebook remains exact"), LoadedPolicy.Codebook == Policy.Codebook && LoadedPolicy.CodebookHash == Policy.CodebookHash);
	FAssetSearchCacheRecord Loaded;
	TestTrue(TEXT("PQ codes remain exact"), ReadRecord(Cache, 7, Loaded) && Loaded.Vector == Record.Vector);
	TArray<float> Decoded;
	TestTrue(TEXT("Decode cached training candidate"), Index.Decode(Loaded.Vector, Decoded));
	TestEqual(TEXT("Decoded dimension"), Decoded.Num(), 4);
	Cache.Create(FString(), Policy);
	IFileManager::Get().Delete(*PQPath);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetSearchCacheCompactTest,
	"System.SemanticSearch.Cache.CompactRecords", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAssetSearchCacheCompactTest::RunTest(const FString& Parameters)
{
	const FString Path = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString() + TEXT(".bin");
	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 8;
	const TArray<FString> Paths = {
		TEXT("/Game/Props/Chair.Chair"),
		TEXT("/Game/Props/Chair.CustomObject"),
		TEXT("/Game/Props/Chair.chair"),
		TEXT("/Game/Props/Chair.Chair:Component"),
		TEXT("/Game/Props/Caf\u00e9.Caf\u00e9"),
		TEXT("/Game/Props/Package"),
		TEXT("/Game/Folder.WithDot/Asset.Asset")
	};
	FAssetSearchCache Cache;
	Cache.Create(Path, Policy);
	TArray<FAssetSearchCacheRecord> Expected;
	for (const FString& AssetPath : Paths)
	{
		for (int32 Payload = 0; Payload < 4; ++Payload)
		{
			FAssetSearchCacheRecord& Record = Expected.AddDefaulted_GetRef();
			Record.ID = Expected.Num();
			Record.AssetPath = AssetPath;
			Record.PackageHash = FIoHash::HashBuffer(*AssetPath, AssetPath.Len() * sizeof(TCHAR));
			if (Payload < 2)
			{
				Record.Vector = {0, 0, 128, 63, 0, 0, 0, 64};
			}
			if (Payload == 0 || Payload == 2)
			{
				Record.Text = FBM25Index::BuildDocument(AssetPath, TEXT("wooden chair chair"), {});
			}
			Record.bPermanentFailure = Payload == 3;
			TestTrue(TEXT("Store optional payloads"), Cache.Put(Record));
		}
	}
	FAssetSearchCacheRecord Invalid = Expected[0];
	Invalid.Vector.Pop();
	TestFalse(TEXT("Wrong vector width is rejected before save"), Cache.Put(Invalid));
	const auto CheckPayloadViews = [this, &Cache, &Expected]()
	{
		FAssetSearchCache::FReadCursor Cursor;
		TArray<FAssetSearchCachePayload> Batch;
		int32 LoadedCount = 0;
		while (!Cursor.bComplete)
		{
			if (!Cache.ReadPayloadBatch(Cursor, [](int64) { return true; }, Batch))
			{
				AddError(TEXT("Could not read payload views"));
				return;
			}
			TestTrue(TEXT("Valid path encodings hydrate without reconstruction"), Cursor.InvalidIDs.IsEmpty());
			for (const FAssetSearchCachePayload& Loaded : Batch)
			{
				const FAssetSearchCacheRecord& Record = Expected[Loaded.ID - 1];
				TestTrue(TEXT("All payload views remain exact after batch buffer growth"),
					Algo::Compare(Loaded.Vector, Record.Vector) && Algo::Compare(Loaded.Text, Record.Text));
				++LoadedCount;
			}
		}
		TestEqual(TEXT("All optional payload and path combinations hydrate"), LoadedCount, Expected.Num());
	};
	CheckPayloadViews();
	TestTrue(TEXT("Save compact records"), Cache.Save(Path));
	TestTrue(TEXT("Reopen compact records"), Cache.Open(Path, Policy));
	CheckPayloadViews();
	for (const FAssetSearchCacheRecord& Record : Expected)
	{
		FAssetSearchCacheRecord Loaded;
		TestTrue(TEXT("Read compact record"), ReadRecord(Cache, Record.ID, Loaded));
		TestTrue(TEXT("Paths reconstruct exactly, including case and Unicode"), Loaded.AssetPath.Equals(Record.AssetPath, ESearchCase::CaseSensitive));
		TestTrue(TEXT("Payloads and hashes remain exact"), Loaded.Vector == Record.Vector && Loaded.Text == Record.Text && Loaded.PackageHash == Record.PackageHash);
		TestEqual(TEXT("Failure-only records survive"), Loaded.bPermanentFailure, Record.bPermanentFailure);
		FAssetSearchCacheRecord Metadata;
		TestTrue(TEXT("Metadata-only reads reconstruct the path"), ReadRecord(Cache, Record.ID, Metadata, true)
			&& Metadata.AssetPath.Equals(Record.AssetPath, ESearchCase::CaseSensitive));
	}
	TArray<uint8> Bytes;
	TestTrue(TEXT("Read compact file framing"), FFileHelper::LoadFileToArray(Bytes, *Path));
	FMemoryReader Reader(Bytes);
	Reader.Seek(45);
	uint32 Magic = 0;
	uint32 RecordSize = 0;
	int64 ID = 0;
	uint32 MetadataBytes = 0;
	uint8 Flags = 0;
	Reader << Magic << RecordSize << ID << MetadataBytes << Flags;
	TestEqual(TEXT("Compact record header is 21 bytes"), Reader.Tell(), int64(66));
	TestEqual(TEXT("Package path omits the duplicate object name"), MetadataBytes, uint32(4 + FCString::Strlen(TEXT("/Game/Props/Chair")) + 1 + 20));
	TestTrue(TEXT("Short-path flag accompanies the omitted name"), (Flags & 4) != 0);
	TestEqual(TEXT("Record has no redundant vector or text lengths"), RecordSize, uint32(21 + MetadataBytes + Expected[0].Vector.Num() + Expected[0].Text.Num() + 4));
	Cache.Create(FString(), Policy);
	// A truncated vector must be rejected from framing without reading its payload.
	FMemoryWriter Writer(Bytes);
	Writer.Seek(49);
	uint32 TruncatedSize = 21 + MetadataBytes + 4;
	Writer << TruncatedSize;
	TestTrue(TEXT("Write truncated framing"), FFileHelper::SaveArrayToFile(Bytes, *Path));
	TestFalse(TEXT("Shared vector width bounds the record"), Cache.Open(Path, Policy));
	Cache.Create(FString(), Policy);
	IFileManager::Get().Delete(*Path);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCompactSearchDocumentTest,
	"System.SemanticSearch.Text.CompactDocuments", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCompactSearchDocumentTest::RunTest(const FString& Parameters)
{
	const auto Search = [](const FBM25Index& Index, FStringView Query)
	{
		TArray<uint32> Scratch;
		const TSharedRef<const TArray<int64>> Filter = MakeShared<TArray<int64>>();
		const TSharedRef<TPromise<TArray<FBM25Result>>> Promise = MakeShared<TPromise<TArray<FBM25Result>>>();
		TFuture<TArray<FBM25Result>> Future = Promise->GetFuture();
		Index.Search(Query, MAX_int32, Filter, Scratch, {}, 0, [Promise](TArray<FBM25Result>&& Results)
		{
			Promise->SetValue(MoveTemp(Results));
		});
		return Future.Get();
	};
	const TArray<FString> Queries = {TEXT("red"), TEXT("green"), TEXT("blue"), TEXT("chair"), TEXT("wooden"), TEXT("marker"), TEXT("term000"), TEXT("term149"), TEXT("shared"), TEXT("caf\u00e9"), TEXT("red blue")};
	const auto Snapshot = [&Queries, &Search](const FBM25Index& Index)
	{
		TArray<TArray<FBM25Result>> Results;
		for (const FString& Query : Queries)
		{
			TArray<FBM25Result>& Matches = Results.Add_GetRef(Search(Index, Query));
			Matches.Sort([](const FBM25Result& A, const FBM25Result& B) { return A.ID < B.ID; });
		}
		return Results;
	};
	const auto Equal = [](const TArray<TArray<FBM25Result>>& A, const TArray<TArray<FBM25Result>>& B)
	{
		if (A.Num() != B.Num())
		{
			return false;
		}
		for (int32 Query = 0; Query < A.Num(); ++Query)
		{
			if (A[Query].Num() != B[Query].Num())
			{
				return false;
			}
			for (int32 Match = 0; Match < A[Query].Num(); ++Match)
			{
				if (A[Query][Match].ID != B[Query][Match].ID || !FMath::IsNearlyEqual(A[Query][Match].Score, B[Query][Match].Score, 0.000001f))
				{
					return false;
				}
			}
		}
		return true;
	};
	FString Repeated;
	for (int32 Index = 0; Index < 300; ++Index)
	{
		Repeated += TEXT("marker ");
	}
	FBM25Index Frequencies;
	TestTrue(TEXT("Load repeated term"), Frequencies.AddDocument(1, FBM25Index::BuildDocument({}, Repeated, {})));
	TestTrue(TEXT("Load single term"), Frequencies.AddDocument(2, FBM25Index::BuildDocument({}, TEXT("marker"), {})));
	const TArray<FBM25Result> FrequencyResults = Search(Frequencies, TEXT("marker"));
	if (TestEqual(TEXT("Both term frequencies are searchable"), FrequencyResults.Num(), 2))
	{
		// 300 tokens retain their document length while the stored frequency saturates at 255.
		TestEqual(TEXT("Repeated term ranks first"), FrequencyResults[0].ID, int64(1));
		TestTrue(TEXT("Saturated frequency retains its expected score"), FMath::IsNearlyEqual(FrequencyResults[0].Score, 0.45117269f, 0.000001f));
		TestEqual(TEXT("Single term ranks second"), FrequencyResults[1].ID, int64(2));
		TestTrue(TEXT("Single frequency retains its expected score"), FMath::IsNearlyEqual(FrequencyResults[1].Score, 0.32970134f, 0.000001f));
	}
	FString ManyTerms;
	for (int32 Index = 0; Index < 150; ++Index)
	{
		ManyTerms += FString::Printf(TEXT("term%03d "), Index);
	}
	const TArray<int64> IDs = {11, 31, 47, 73};
	const TArray<FString> Paths = {TEXT(""), TEXT("/Game/Chair.Chair"), TEXT(""), TEXT("/Game/Caf\u00e9.Caf\u00e9")};
	const TArray<FString> Captions = {TEXT("red green blue"), TEXT("wooden chair chair blue"), Repeated, ManyTerms};
	FBM25Index Loaded;
	for (int32 Index = 0; Index < IDs.Num(); ++Index)
	{
		TestTrue(TEXT("Compact document loads"), Loaded.AddDocument(IDs[Index], FBM25Index::BuildDocument(Paths[Index], Captions[Index], {})));
	}
	TestEqual(TEXT("All documents are resident"), Loaded.GetCount(), int64(IDs.Num()));
	const TArray<TArray<FBM25Result>> BeforeCompact = Snapshot(Loaded);
	Loaded.Compact();
	TestTrue(TEXT("Compaction preserves scores and membership"), Equal(BeforeCompact, Snapshot(Loaded)));
	TestTrue(TEXT("Empty input has no document"), FBM25Index::BuildDocument({}, {}, {}).IsEmpty());
	const TArray<uint8> Valid = FBM25Index::BuildDocument({}, TEXT("red red blue"), {});
	for (int32 Length = 0; Length < Valid.Num(); ++Length)
	{
		TestFalse(TEXT("Every truncated document is rejected"), Loaded.AddDocument(IDs[0], MakeArrayView(Valid).Left(Length)));
	}
	TArray<TArray<uint8>> InvalidDocuments;
	TArray<uint8>& LongCount = InvalidDocuments.Add_GetRef(Valid);
	LongCount[2] = 0xff;
	TArray<uint8>& EmptyLength = InvalidDocuments.Add_GetRef(Valid);
	EmptyLength[0] = EmptyLength[1] = 0;
	TArray<uint8>& Trailing = InvalidDocuments.Add_GetRef(Valid);
	Trailing.Add(0);
	TArray<uint8>& ZeroFrequency = InvalidDocuments.Add_GetRef(Valid);
	ZeroFrequency.Last() = 0;
	TArray<uint8>& UnitException = InvalidDocuments.Add_GetRef(Valid);
	UnitException.Last() = 1;
	TArray<uint8>& DuplicateHash = InvalidDocuments.Add_GetRef(Valid);
	FMemory::Memcpy(DuplicateHash.GetData() + 7, DuplicateHash.GetData() + 3, 4);
	TArray<uint8>& UnusedMaskBit = InvalidDocuments.Add_GetRef(Valid);
	UnusedMaskBit[11] |= 0x80;
	for (const TArray<uint8>& Invalid : InvalidDocuments)
	{
		TestFalse(TEXT("Malformed document cannot replace an existing document"), Loaded.AddDocument(IDs[0], Invalid));
	}
	TestEqual(TEXT("Rejected documents preserve resident count"), Loaded.GetCount(), int64(IDs.Num()));
	TestTrue(TEXT("Rejected documents preserve search results"), Equal(BeforeCompact, Snapshot(Loaded)));

	TArray<TArray<uint8>> EncodedDocuments;
	for (int32 Index = 0; Index < 64; ++Index)
	{
		EncodedDocuments.Add(FBM25Index::BuildDocument({}, ManyTerms + TEXT("shared shared shared"), {}));
	}
	TArray<FBM25Index::FDocument> BatchDocuments;
	FBM25Index Reference;
	for (int32 Index = 0; Index < EncodedDocuments.Num(); ++Index)
	{
		const int64 ID = 1000 + Index;
		BatchDocuments.Add(FBM25Index::FDocument{ID, EncodedDocuments[Index]});
		TestTrue(TEXT("Load individual reference document"), Reference.AddDocument(ID, EncodedDocuments[Index]));
	}
	FBM25Index Batched;
	TestTrue(TEXT("Prepare a compacted document to replace"), Batched.AddDocument(1001, Valid));
	Batched.Compact();
	TestEqual(TEXT("Batch reconstructs all selected documents"), Batched.AddDocuments(BatchDocuments), BatchDocuments.Num());
	TestTrue(TEXT("Batched and individual loads return identical scores and IDs"), Equal(Snapshot(Reference), Snapshot(Batched)));
	Batched.Compact();
	TestTrue(TEXT("Compacted batch preserves search results"), Equal(Snapshot(Reference), Snapshot(Batched)));
	TestTrue(TEXT("Replace reference document"), Reference.AddDocument(1000, Valid));
	TestTrue(TEXT("Re-add after compaction"), Batched.AddDocument(1000, Valid));
	TestTrue(TEXT("Replacements preserve equivalent results"), Equal(Snapshot(Reference), Snapshot(Batched)));
	Reference.Remove(1002);
	const int64 RemovedIDs[] = {1002};
	Batched.Remove(RemovedIDs);
	TestTrue(TEXT("Batch removal preserves another document's replacement postings"), Equal(Snapshot(Reference), Snapshot(Batched)));
	Batched.Compact();
	TestTrue(TEXT("Compaction after batch removal preserves replacement scores and IDs"), Equal(Snapshot(Reference), Snapshot(Batched)));
	Reference.Remove(1000);
	Batched.Remove(1000);
	TestTrue(TEXT("Removal preserves equivalent results"), Equal(Snapshot(Reference), Snapshot(Batched)));
	TArray<TArray<uint8>> Replacements;
	Replacements.Reserve(EncodedDocuments.Num());
	BatchDocuments.Reset();
	for (int32 Index = 0; Index < EncodedDocuments.Num(); ++Index)
	{
		const int64 ID = 1000 + Index;
		Replacements.Add(FBM25Index::BuildDocument({}, Index % 2 == 0 ? TEXT("red red blue shared") : TEXT("green shared shared shared"), {}));
		BatchDocuments.Add(FBM25Index::FDocument{ID, Replacements.Last()});
		Reference.AddDocument(ID, Replacements.Last());
	}
	TestEqual(TEXT("Replace mixed compacted and staged documents in one batch"), Batched.AddDocuments(BatchDocuments), BatchDocuments.Num());
	TestTrue(TEXT("Batched replacements preserve exact term frequencies and scores"), Equal(Snapshot(Reference), Snapshot(Batched)));
	TestEqual(TEXT("Replacing the staging batch again retains the count"), Batched.AddDocuments(BatchDocuments), BatchDocuments.Num());
	TestTrue(TEXT("Repeated replacements do not duplicate postings"), Equal(Snapshot(Reference), Snapshot(Batched)));
	const FBM25Index::FDocument InvalidBatch[] = {{1000, {}}, {1001, {}}};
	TestEqual(TEXT("Invalid replacements preserve existing documents"), Batched.AddDocuments(InvalidBatch), 0);
	TestTrue(TEXT("Rejected batch leaves search results intact"), Equal(Snapshot(Reference), Snapshot(Batched)));
	Batched.Compact();
	TestTrue(TEXT("Compacting replacements preserves search scores"), Equal(Snapshot(Reference), Snapshot(Batched)));
	Batched.Clear();
	TestEqual(TEXT("Clear releases all documents"), Batched.GetCount(), int64(0));
	TestTrue(TEXT("Cleared index returns no results"), Search(Batched, TEXT("shared")).IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAssetSearchCacheSelectedReadTest,
	"System.SemanticSearch.Cache.SelectedReads", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAssetSearchCacheSelectedReadTest::RunTest(const FString& Parameters)
{
	const FString Path = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString() + TEXT(".cache");
	const FString CollectionPath = FPaths::ProjectIntermediateDir() / TEXT("SemanticSearchTests") / FGuid::NewGuid().ToString() + TEXT(".cache");
	ON_SCOPE_EXIT
	{
		IFileManager::Get().Delete(*Path);
		IFileManager::Get().Delete(*CollectionPath);
	};
	FAssetSearchCachePolicy Policy;
	Policy.Dimension = 2;
	Policy.VectorBytes = 8;
	const auto MakeRecord = [](int64 ID, uint8 Seed)
	{
		FAssetSearchCacheRecord Record;
		Record.ID = ID;
		Record.AssetPath = FString::Printf(TEXT("/Game/SelectedReads/Asset%lld.Asset%lld"), ID, ID);
		Record.PackageHash = FIoHash::HashBuffer(&ID, sizeof(ID));
		Record.Vector = {Seed, 1, 2, 3, 4, 5, 6, 7};
		// Enough payload per record that the file spans many lookup checkpoints.
		Record.Text.Init(Seed, 200);
		return Record;
	};
	const auto MakeFixture = [&MakeRecord](int64 ID)
	{
		return MakeRecord(ID, uint8((ID / 10) % 251));
	};
	const auto ReadIDs = [](const FAssetSearchCache& Source, TArray<int64> IDs, TArray<FAssetSearchCacheRecord>& OutRecords,
		TArray<int64>& OutInvalidIDs, bool bMetadataOnly = false)
	{
		const bool bComplete = Source.ReadSelected(IDs, OutRecords, OutInvalidIDs, bMetadataOnly);
		TArray<int64> FoundIDs;
		for (const FAssetSearchCacheRecord& Record : OutRecords)
		{
			FoundIDs.Add(Record.ID);
		}
		return TPair<bool, TArray<int64>>(bComplete, MoveTemp(FoundIDs));
	};
	const auto IsSameRecord = [](const FAssetSearchCacheRecord& Actual, const FAssetSearchCacheRecord& Expected)
	{
		return Actual.ID == Expected.ID && Actual.AssetPath == Expected.AssetPath && Actual.PackageHash == Expected.PackageHash
			&& Actual.Vector == Expected.Vector && Actual.Text == Expected.Text && Actual.bHasVector && Actual.bHasText;
	};

	constexpr int32 RecordCount = 3000;
	// Larger than the bytes buffered per lookup interval, so a full read must also fetch its remainder.
	FAssetSearchCacheRecord Large = MakeRecord(15005, 3);
	Large.Text.SetNumUninitialized(40 * 1024);
	for (int32 Index = 0; Index < Large.Text.Num(); ++Index)
	{
		Large.Text[Index] = uint8(Index % 251);
	}
	TArray<FAssetSearchCacheRecord> Records;
	TArray<int64> InvalidIDs;
	{
		FAssetSearchCache Cache;
		Cache.Create(Path, Policy);
		for (int32 Index = 1; Index <= RecordCount; ++Index)
		{
			if (!Cache.Put(MakeFixture(Index * 10)))
			{
				AddError(TEXT("Could not stage a selected-read fixture."));
				return false;
			}
		}
		if (!TestTrue(TEXT("Stage a record larger than one lookup interval"), Cache.Put(Large)))
		{
			return false;
		}
		if (!TestTrue(TEXT("Persist the selected-read fixture"), Cache.Save(Path)))
		{
			return false;
		}
		TestTrue(TEXT("Fixture spans several lookup checkpoints"), IFileManager::Get().FileSize(*Path) > 8 * 64 * 1024);

		TPair<bool, TArray<int64>> Read = ReadIDs(Cache, {5, 10, 15000, 29990, 30000, 30010}, Records, InvalidIDs);
		TestTrue(TEXT("Exact reads of persisted records complete"), Read.Key);
		TestTrue(TEXT("Exact reads return hits in ID order and skip misses"), Read.Value == TArray<int64>({10, 15000, 29990, 30000}));
		TestTrue(TEXT("Exact reads report no damaged records"), InvalidIDs.IsEmpty());
		if (Records.Num() == 4)
		{
			TestTrue(TEXT("First record payload is exact"), IsSameRecord(Records[0], MakeFixture(10)));
			TestTrue(TEXT("Middle record payload is exact"), IsSameRecord(Records[1], MakeFixture(15000)));
			TestTrue(TEXT("Last record payload is exact"), IsSameRecord(Records[3], MakeFixture(30000)));
		}

		Read = ReadIDs(Cache, {15000}, Records, InvalidIDs, true);
		TestTrue(TEXT("Metadata-only read finds the record"), Read.Key && Read.Value == TArray<int64>({15000}));
		if (Records.Num() == 1)
		{
			const FAssetSearchCacheRecord Expected = MakeFixture(15000);
			TestTrue(TEXT("Metadata-only read decodes identity, version, and flags without payloads"),
				Records[0].AssetPath == Expected.AssetPath && Records[0].PackageHash == Expected.PackageHash
				&& Records[0].bHasVector && Records[0].bHasText && Records[0].Vector.IsEmpty() && Records[0].Text.IsEmpty());
		}

		bool bMatchesSequential = true;
		for (const int64 ID : {int64(10), int64(6550), int64(6560), int64(21230), int64(30000)})
		{
			FAssetSearchCacheRecord Sequential;
			Read = ReadIDs(Cache, {ID}, Records, InvalidIDs);
			bMatchesSequential &= ReadRecord(Cache, ID, Sequential) && Records.Num() == 1 && IsSameRecord(Records[0], Sequential);
		}
		TestTrue(TEXT("Exact reads match sequential traversal"), bMatchesSequential);

		Read = ReadIDs(Cache, {15000, 15005, 15010}, Records, InvalidIDs);
		TestTrue(TEXT("A record larger than one interval is read between its neighbours"),
			Read.Key && Read.Value == TArray<int64>({15000, 15005, 15010}) && InvalidIDs.IsEmpty());
		if (Records.Num() == 3)
		{
			FAssetSearchCacheRecord Sequential;
			TestTrue(TEXT("Oversized record payload is exact"), IsSameRecord(Records[1], Large)
				&& ReadRecord(Cache, 15005, Sequential) && IsSameRecord(Records[1], Sequential));
			TestTrue(TEXT("Records around an oversized record are exact"),
				IsSameRecord(Records[0], MakeFixture(15000)) && IsSameRecord(Records[2], MakeFixture(15010)));
		}

		Read = ReadIDs(Cache, {15005, 15010}, Records, InvalidIDs, true);
		TestTrue(TEXT("Metadata-only reads find an oversized record and its neighbour"),
			Read.Key && Read.Value == TArray<int64>({15005, 15010}) && InvalidIDs.IsEmpty());
		if (Records.Num() == 2)
		{
			FAssetSearchCacheRecord Sequential;
			TestTrue(TEXT("Metadata-only oversized record decodes without payloads"),
				ReadRecord(Cache, 15005, Sequential, true) && Records[0].AssetPath == Sequential.AssetPath
				&& Records[0].AssetPath == Large.AssetPath && Records[0].PackageHash == Large.PackageHash
				&& Records[0].bHasVector && Records[0].bHasText && Records[0].Vector.IsEmpty() && Records[0].Text.IsEmpty());
		}

		// Spans several intervals, so consecutive hits share an interval or continue into the next one.
		TArray<int64> RunIDs;
		for (int64 ID = 20000; ID <= 23000; ID += 30)
		{
			RunIDs.Add(ID);
		}
		Read = ReadIDs(Cache, RunIDs, Records, InvalidIDs);
		bool bRunMatches = Read.Key && Read.Value == RunIDs && InvalidIDs.IsEmpty();
		for (int32 Index = 0; bRunMatches && Index < Records.Num(); ++Index)
		{
			FAssetSearchCacheRecord Sequential;
			bRunMatches = IsSameRecord(Records[Index], MakeFixture(RunIDs[Index]))
				&& ReadRecord(Cache, RunIDs[Index], Sequential) && IsSameRecord(Records[Index], Sequential);
		}
		TestTrue(TEXT("Hits in the same and adjacent intervals are exact"), bRunMatches);

		TestTrue(TEXT("Stage a replacement"), Cache.Put(MakeRecord(20, 99)));
		TestTrue(TEXT("Stage a deletion"), Cache.Remove(30));
		Read = ReadIDs(Cache, {20, 30, 40}, Records, InvalidIDs);
		TestTrue(TEXT("Pending replacements and deletions take precedence over the file"), Read.Key && Read.Value == TArray<int64>({20, 40}));
		TestTrue(TEXT("Pending replacement payload is returned"), Records.Num() == 2 && Records[0].Vector[0] == 99);

		TestTrue(TEXT("Persist pending changes"), Cache.Save(Path));
		TestFalse(TEXT("Saved cache is clean"), Cache.IsDirty());
		Read = ReadIDs(Cache, {20, 30, 40, 29990}, Records, InvalidIDs);
		TestTrue(TEXT("Lookups follow the rewritten file"), Read.Key && Read.Value == TArray<int64>({20, 40, 29990}));
		TestTrue(TEXT("Rewritten replacement payload is returned"), !Records.IsEmpty() && Records[0].Vector[0] == 99);
	}

	{
		FAssetSearchCache Reopened;
		FAssetSearchCachePolicy SavedPolicy;
		if (!TestTrue(TEXT("Reopen the selected-read fixture"), Reopened.Open(Path, SavedPolicy)))
		{
			return false;
		}
		const TPair<bool, TArray<int64>> Read = ReadIDs(Reopened, {10, 20, 30, 15000, 30000}, Records, InvalidIDs);
		TestTrue(TEXT("Opening builds the lookup index"), Read.Key && Read.Value == TArray<int64>({10, 20, 15000, 30000}));
	}

	{
		FAssetSearchCache Deferred;
		Deferred.Create(Path, Policy, true);
		TestTrue(TEXT("Stage an update while the file is unread"), Deferred.Put(MakeRecord(99999, 7)));
		const TPair<bool, TArray<int64>> Read = ReadIDs(Deferred, {10, 99999}, Records, InvalidIDs);
		TestFalse(TEXT("An unread file makes persisted records unknown, not absent"), Read.Key);
		TestTrue(TEXT("Pending updates remain readable while the file is unread"), Read.Value == TArray<int64>({99999}));
	}

	{
		TArray<uint8> Bytes;
		if (!TestTrue(TEXT("Load fixture bytes"), FFileHelper::LoadFileToArray(Bytes, *Path)))
		{
			return false;
		}
		// The last record's checksum ends the file.
		Bytes.Last() ^= 0xFF;
		if (!TestTrue(TEXT("Damage the last record"), FFileHelper::SaveArrayToFile(Bytes, *Path)))
		{
			return false;
		}
		FAssetSearchCache Damaged;
		FAssetSearchCachePolicy SavedPolicy;
		TestTrue(TEXT("Damaged payloads do not prevent opening"), Damaged.Open(Path, SavedPolicy));
		TPair<bool, TArray<int64>> Read = ReadIDs(Damaged, {30000}, Records, InvalidIDs);
		TestTrue(TEXT("A damaged selected record is reported, not returned"), Read.Value.IsEmpty() && InvalidIDs == TArray<int64>({30000}));
		Read = ReadIDs(Damaged, {29990}, Records, InvalidIDs);
		TestTrue(TEXT("Neighbouring records stay readable"), Read.Key && Read.Value == TArray<int64>({29990}) && InvalidIDs.IsEmpty());
	}

	{
		FSearchCacheCollection Collection;
		Collection.Create(CollectionPath, Policy);
		TestTrue(TEXT("Stage collection records"), Collection.Put(MakeRecord(100, 1)) && Collection.Put(MakeRecord(200, 2)));
		TestTrue(TEXT("Persist the collection"), Collection.Save(CollectionPath));
		TestTrue(TEXT("Remove a persisted record by ID"), Collection.Remove(int64(100)));
		TestTrue(TEXT("Removing a missing ID succeeds"), Collection.Remove(int64(12345)));
		const TArray<int64> IDs = {100, 200, 12345};
		TestTrue(TEXT("Collection lookups complete"), Collection.ReadSelected(IDs, Records, InvalidIDs));
		TestTrue(TEXT("Removed record is gone and the other remains"), Records.Num() == 1 && Records[0].ID == 200);
	}
	return true;
}

}

#endif
