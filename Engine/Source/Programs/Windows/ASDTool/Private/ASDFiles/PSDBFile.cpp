// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PSDBFile.h"
#include "Commands/ASDToolCommands.h"  // LogASDTool
#include "Utils/ASDSqlUtils.h"      // SqlExec / SqlPrepare

#include "IncludeSQLite.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Math/NumericLimits.h"
#include "Serialization/Archive.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

namespace ASDTool
{

// ================================================================================================
// PSDB schema -- copied verbatim from FortBRGPUTestbed PSDB via sqlite3 .schema (2026-05-27).
// Must stay byte-identical to what D3D12StateObjectCompiler emits or it refuses to read the
// resulting file. Split in two so the grouped layout can build the indexes after the rows; the
// statements themselves are unchanged.
// ================================================================================================

static const char* kPsdbTableSchemaSql =
	"CREATE TABLE app_id(id INTEGER PRIMARY KEY, exe_path TEXT, app_name TEXT, engine_name TEXT, app_version INTEGER, engine_version INTEGER, app_profile_version INTEGER);"
	"CREATE TABLE compiler_id(id INTEGER PRIMARY KEY, abi INTEGER, version INTEGER, family TEXT);"
	"CREATE TABLE groupkeys(keyid INTEGER PRIMARY KEY, key BLOB, version INTEGER);"
	"CREATE TABLE groups(groupkeyid INTEGER REFERENCES groupkeys(keyid) ON DELETE CASCADE, valuekeyid INTEGER);"
	"CREATE TABLE keys(keyid INTEGER PRIMARY KEY, key BLOB, last_accessed REAL);"
	"CREATE TABLE vals(keyid INTEGER REFERENCES keys(keyid) ON DELETE CASCADE, type INTEGER, value BLOB);";

static const char* kPsdbIndexSchemaSql =
	"CREATE UNIQUE INDEX groupkey_index ON groupkeys(key);"
	"CREATE UNIQUE INDEX key_index ON keys(key);"
	"CREATE INDEX lru ON keys(last_accessed DESC);"
	"CREATE UNIQUE INDEX value_index ON vals(keyid, type);";


// ================================================================================================
// SQLite header constants the D3D12 runtime requires to recognize a file as a PSDB.
// Extracted 2026-06-03 from a known-good PSDB produced by D3D12StateObjectCompiler.exe.
// These are NOT exposed in the AgilitySDK public headers -- they are an undocumented runtime
// handshake. Re-verify after AgilitySDK upgrades.
// ================================================================================================

inline constexpr int32 kPsdbSqliteApplicationId = -741266213;  // 0xD3D12CDB (signed-int reinterpretation)
inline constexpr int32 kPsdbSqliteUserVersion   = 5;


// ================================================================================================
// SQL backend
// ================================================================================================

static bool ValidatePSDBEntryShapes(TConstArrayView<FPSDBEntry> Entries)
{
	for (int32 Index = 0; Index < Entries.Num(); ++Index)
	{
		const FPSDBEntry& Entry = Entries[Index];
		if (Entry.ValueKeys.Num() != Entry.Values.Num() || Entry.ValueKeys.Num() != Entry.Types.Num())
		{
			UE_LOGF(LogASDTool, Error,
				"WritePSDBEntries: entry %d has mismatched ValueKeys (%d), Values (%d), and Types (%d)",
				Index, Entry.ValueKeys.Num(), Entry.Values.Num(), Entry.Types.Num());
			return false;
		}

		// A null pointer with a zero-length sqlite3_bind_blob call binds SQL NULL, not a PSDB key.
		if (Entry.GroupKey.IsEmpty())
		{
			UE_LOGF(LogASDTool, Error, "WritePSDBEntries: entry %d has an empty GroupKey", Index);
			return false;
		}
		for (int32 ValueKeyIndex = 0; ValueKeyIndex < Entry.ValueKeys.Num(); ++ValueKeyIndex)
		{
			if (Entry.ValueKeys[ValueKeyIndex].IsEmpty())
			{
				UE_LOGF(LogASDTool, Error,
					"WritePSDBEntries: entry %d has an empty ValueKey at index %d", Index, ValueKeyIndex);
				return false;
			}
		}
	}
	return true;
}

static bool PreparePSDBOutputPath(const FString& Path)
{
	const FString Directory = FPaths::GetPath(Path);
	if (!Directory.IsEmpty() && !IFileManager::Get().MakeDirectory(*Directory, /*Tree=*/true))
	{
		UE_LOGF(LogASDTool, Error, "WritePSDBEntries: cannot create output directory: %ls", *Directory);
		return false;
	}
	if (FPaths::FileExists(Path) && !IFileManager::Get().Delete(*Path))
	{
		UE_LOGF(LogASDTool, Error, "WritePSDBEntries: cannot delete existing output: %ls", *Path);
		return false;
	}
	// A journal left behind by an earlier database at this path is treated as a hot journal the
	// next time SQLite opens the file, so the siblings have to go with the file they belong to.
	const TCHAR* JournalSuffixes[] = { TEXT("-journal"), TEXT("-wal"), TEXT("-shm") };
	for (const TCHAR* Suffix : JournalSuffixes)
	{
		const FString SiblingPath = Path + Suffix;
		if (FPaths::FileExists(SiblingPath) && !IFileManager::Get().Delete(*SiblingPath))
		{
			UE_LOGF(LogASDTool, Error, "WritePSDBEntries: cannot delete stale journal: %ls", *SiblingPath);
			return false;
		}
	}
	return true;
}

static bool WritePSDBMetadataRowsSql(sqlite3* DB, const FPSDBMetadata& Meta)
{
	// compiler_id row -- single row, id=0.
	{
		sqlite3_stmt* Stmt = nullptr;
		if (!SqlPrepare(DB,
			"INSERT OR REPLACE INTO compiler_id (id, abi, version, family) VALUES (0, ?, ?, ?)",
			&Stmt))
		{
			return false;
		}
		sqlite3_bind_int64(Stmt, 1, (int64)Meta.Abi);
		sqlite3_bind_int64(Stmt, 2, (int64)Meta.CompilerVersion);
		const FTCHARToUTF8 FamilyUtf8(*Meta.Family);
		sqlite3_bind_text (Stmt, 3, FamilyUtf8.Get(), FamilyUtf8.Length(), SQLITE_TRANSIENT);
		const int32 Rc = sqlite3_step(Stmt);
		sqlite3_finalize(Stmt);
		if (Rc != SQLITE_DONE)
		{
			UE_LOGF(LogASDTool, Error, "WritePSDBEntries(Sql): failed to insert compiler_id (rc=%d)", Rc);
			return false;
		}
	}

	// app_id row -- single row, id=0.
	{
		sqlite3_stmt* Stmt = nullptr;
		if (!SqlPrepare(DB,
			"INSERT OR REPLACE INTO app_id "
			"(id, exe_path, app_name, engine_name, app_version, engine_version, app_profile_version) "
			"VALUES (0, ?, ?, ?, ?, ?, ?)",
			&Stmt))
		{
			return false;
		}
		const FTCHARToUTF8 ExeUtf8   (*Meta.ExeFilename);
		const FTCHARToUTF8 AppUtf8   (*Meta.AppName);
		const FTCHARToUTF8 EngineUtf8(*Meta.EngineName);
		sqlite3_bind_text (Stmt, 1, ExeUtf8.Get(),    ExeUtf8.Length(),    SQLITE_TRANSIENT);
		sqlite3_bind_text (Stmt, 2, AppUtf8.Get(),    AppUtf8.Length(),    SQLITE_TRANSIENT);
		sqlite3_bind_text (Stmt, 3, EngineUtf8.Get(), EngineUtf8.Length(), SQLITE_TRANSIENT);
		sqlite3_bind_int64(Stmt, 4, (int64)Meta.AppVersion);
		sqlite3_bind_int64(Stmt, 5, (int64)Meta.EngineVersion);
		sqlite3_bind_int64(Stmt, 6, (int64)Meta.AppProfileVersion);
		const int32 Rc = sqlite3_step(Stmt);
		sqlite3_finalize(Stmt);
		if (Rc != SQLITE_DONE)
		{
			UE_LOGF(LogASDTool, Error, "WritePSDBEntries(Sql): failed to insert app_id (rc=%d)", Rc);
			return false;
		}
	}

	return true;
}

// Map keyed by byte views borrowed from the entries being written.
struct FByteViewIdMapKeyFuncs : BaseKeyFuncs<TPair<TConstArrayView<uint8>, int64>, TConstArrayView<uint8>, false>
{
	static KeyInitType GetSetKey(ElementInitType Element)
	{
		return Element.Key;
	}

	static bool Matches(KeyInitType A, KeyInitType B)
	{
		return A.Num() == B.Num() && FMemory::Memcmp(A.GetData(), B.GetData(), A.Num()) == 0;
	}

	static uint32 GetKeyHash(KeyInitType Key)
	{
		return FCrc::MemCrc32(Key.GetData(), Key.Num());
	}
};
using FByteViewIdMap = TMap<TConstArrayView<uint8>, int64, FDefaultSetAllocator, FByteViewIdMapKeyFuncs>;

struct FGroupedValueRef
{
	int32 EntryIndex = 0;
	int32 ValueIndex = 0;
};

/** One keys row with its vals rows: the first value seen for each type, as INSERT OR IGNORE keeps. */
struct FGroupedValueKey
{
	TConstArrayView<uint8>                        Key;
	TArray<FGroupedValueRef, TInlineAllocator<2>> Values;
	uint64                                        SortPrefix = 0;
	int32                                         SortSize = 0;
};

/** Writes the four content tables with value keys ordered by the leading bytes and size of their
 *  object code, so similar shader binaries are adjacent in the image and compress together.
 *  Rows, values and associations match the insertion-order writer; only row ids and physical order
 *  differ. Readers find rows through the key indexes. */
static bool WriteGroupedPSDBRows(sqlite3* DB, TConstArrayView<FPSDBEntry> Entries)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WriteGroupedPSDBRows);
	const double StartTime = FPlatformTime::Seconds();

	TArray<FGroupedValueKey> UniqueKeys;
	FByteViewIdMap KeyToId;
	for (int32 EntryIndex = 0; EntryIndex < Entries.Num(); ++EntryIndex)
	{
		const FPSDBEntry& Entry = Entries[EntryIndex];
		for (int32 ValueIndex = 0; ValueIndex < Entry.ValueKeys.Num(); ++ValueIndex)
		{
			const TConstArrayView<uint8> KeyView(Entry.ValueKeys[ValueIndex]);
			int32 UniqueIndex = UniqueKeys.Num();
			if (const int64* Found = KeyToId.Find(KeyView))
			{
				UniqueIndex = static_cast<int32>(*Found);
			}
			else
			{
				KeyToId.Add(KeyView, UniqueIndex);
				UniqueKeys.AddDefaulted_GetRef().Key = KeyView;
			}

			FGroupedValueKey& Unique = UniqueKeys[UniqueIndex];
			const D3D12_COMPILER_VALUE_TYPE Type = Entry.Types[ValueIndex];
			const bool bTypeSeen = Unique.Values.ContainsByPredicate([Entries, Type](const FGroupedValueRef& Ref)
			{
				return Entries[Ref.EntryIndex].Types[Ref.ValueIndex] == Type;
			});
			if (!bTypeSeen)
			{
				Unique.Values.Add({ EntryIndex, ValueIndex });
			}
		}
	}

	// Sort on the object code, or the first value when a key has none. The first 8 bytes are
	// compared big-endian with zero padding; key bytes make the order total and input independent.
	for (FGroupedValueKey& Unique : UniqueKeys)
	{
		Unique.Values.Sort([Entries](const FGroupedValueRef& A, const FGroupedValueRef& B)
		{
			return Entries[A.EntryIndex].Types[A.ValueIndex] < Entries[B.EntryIndex].Types[B.ValueIndex];
		});
		const FGroupedValueRef* SortRef = Unique.Values.FindByPredicate([Entries](const FGroupedValueRef& Ref)
		{
			return Entries[Ref.EntryIndex].Types[Ref.ValueIndex] == D3D12_COMPILER_VALUE_TYPE_OBJECT_CODE;
		});
		if (!SortRef)
		{
			SortRef = &Unique.Values[0];
		}
		const TArray<uint8>& SortValue = Entries[SortRef->EntryIndex].Values[SortRef->ValueIndex];
		for (int32 ByteIndex = 0; ByteIndex < 8; ++ByteIndex)
		{
			const uint8 Byte = ByteIndex < SortValue.Num() ? SortValue[ByteIndex] : 0;
			Unique.SortPrefix = (Unique.SortPrefix << 8) | Byte;
		}
		Unique.SortSize = SortValue.Num();
	}
	UniqueKeys.Sort([](const FGroupedValueKey& A, const FGroupedValueKey& B)
	{
		if (A.SortPrefix != B.SortPrefix)
		{
			return A.SortPrefix < B.SortPrefix;
		}
		if (A.SortSize != B.SortSize)
		{
			return A.SortSize < B.SortSize;
		}
		const int32 Compare = FMemory::Memcmp(A.Key.GetData(), B.Key.GetData(), FMath::Min(A.Key.Num(), B.Key.Num()));
		return Compare != 0 ? Compare < 0 : A.Key.Num() < B.Key.Num();
	});
	for (int32 Index = 0; Index < UniqueKeys.Num(); ++Index)
	{
		KeyToId.FindChecked(UniqueKeys[Index].Key) = Index + 1;
	}
	const double SortSeconds = FPlatformTime::Seconds() - StartTime;

	sqlite3_stmt* StmtInsGK  = nullptr;
	sqlite3_stmt* StmtInsKey = nullptr;
	sqlite3_stmt* StmtInsVal = nullptr;
	sqlite3_stmt* StmtInsGrp = nullptr;
	ON_SCOPE_EXIT
	{
		sqlite3_finalize(StmtInsGK);
		sqlite3_finalize(StmtInsKey);
		sqlite3_finalize(StmtInsVal);
		sqlite3_finalize(StmtInsGrp);
	};
	// Plain INSERTs: duplicates are removed above, and the unique indexes built afterwards would
	// fail on any that slipped through.
	if (!SqlPrepare(DB, "INSERT INTO groupkeys (keyid, key, version) VALUES (?, ?, ?)", &StmtInsGK) ||
		!SqlPrepare(DB, "INSERT INTO keys (keyid, key, last_accessed) VALUES (?, ?, ?)", &StmtInsKey) ||
		!SqlPrepare(DB, "INSERT INTO vals (keyid, type, value) VALUES (?, ?, ?)", &StmtInsVal) ||
		!SqlPrepare(DB, "INSERT INTO groups (groupkeyid, valuekeyid) VALUES (?, ?)", &StmtInsGrp))
	{
		return false;
	}

	auto StepInsert = [DB](sqlite3_stmt* Stmt) -> bool
	{
		const int32 Rc = sqlite3_step(Stmt);
		sqlite3_reset(Stmt);
		if (Rc != SQLITE_DONE)
		{
			UE_LOGF(LogASDTool, Error, "WritePSDBEntries(Sql, grouped): sqlite3_step failed (rc=%d): %hs", Rc, sqlite3_errmsg(DB));
			return false;
		}
		return true;
	};

	// Group keys in first-seen order; the first version wins, as with INSERT OR IGNORE.
	FByteViewIdMap GroupKeyToId;
	for (const FPSDBEntry& Entry : Entries)
	{
		const TConstArrayView<uint8> GroupKeyView(Entry.GroupKey);
		if (GroupKeyToId.Contains(GroupKeyView))
		{
			continue;
		}
		const int64 GroupKeyId = GroupKeyToId.Num() + 1;
		GroupKeyToId.Add(GroupKeyView, GroupKeyId);
		sqlite3_bind_int64(StmtInsGK, 1, GroupKeyId);
		sqlite3_bind_blob (StmtInsGK, 2, GroupKeyView.GetData(), GroupKeyView.Num(), SQLITE_STATIC);
		sqlite3_bind_int  (StmtInsGK, 3, (int32)Entry.GroupVersion);
		if (!StepInsert(StmtInsGK))
		{
			return false;
		}
	}

	// One timestamp for the whole file; see the insertion-order writer for why it must be recent.
	const double LastAccessed = (double)FDateTime::UtcNow().ToUnixTimestamp();
	for (int32 Index = 0; Index < UniqueKeys.Num(); ++Index)
	{
		const FGroupedValueKey& Unique = UniqueKeys[Index];
		const int64 KeyId = Index + 1;
		sqlite3_bind_int64 (StmtInsKey, 1, KeyId);
		sqlite3_bind_blob  (StmtInsKey, 2, Unique.Key.GetData(), Unique.Key.Num(), SQLITE_STATIC);
		sqlite3_bind_double(StmtInsKey, 3, LastAccessed);
		if (!StepInsert(StmtInsKey))
		{
			return false;
		}
		for (const FGroupedValueRef& Ref : Unique.Values)
		{
			const FPSDBEntry& Entry = Entries[Ref.EntryIndex];
			const TArray<uint8>& Value = Entry.Values[Ref.ValueIndex];
			sqlite3_bind_int64(StmtInsVal, 1, KeyId);
			sqlite3_bind_int  (StmtInsVal, 2, (int32)Entry.Types[Ref.ValueIndex]);
			sqlite3_bind_blob (StmtInsVal, 3, Value.GetData(), Value.Num(), SQLITE_STATIC);
			if (!StepInsert(StmtInsVal))
			{
				return false;
			}
		}
	}

	// groups has no unique index: one row per entry value, exactly as the insertion-order writer.
	int64 NumGroupRows = 0;
	for (const FPSDBEntry& Entry : Entries)
	{
		const int64 GroupKeyId = GroupKeyToId.FindChecked(TConstArrayView<uint8>(Entry.GroupKey));
		for (const TArray<uint8>& ValueKey : Entry.ValueKeys)
		{
			sqlite3_bind_int64(StmtInsGrp, 1, GroupKeyId);
			sqlite3_bind_int64(StmtInsGrp, 2, KeyToId.FindChecked(TConstArrayView<uint8>(ValueKey)));
			if (!StepInsert(StmtInsGrp))
			{
				return false;
			}
			++NumGroupRows;
		}
	}

	UE_LOGF(LogASDTool, Display,
		"WritePSDBEntries(Sql, grouped): %d value key(s), %d group key(s), %lld group row(s); sort %.2fs, insert %.2fs",
		UniqueKeys.Num(), GroupKeyToId.Num(), NumGroupRows, SortSeconds, FPlatformTime::Seconds() - StartTime - SortSeconds);
	return true;
}

static bool WritePSDBEntriesToDb(
	sqlite3*                    DB,
	const FPSDBMetadata&        Meta,
	TConstArrayView<FPSDBEntry> Entries,
	EPSDBValueLayout            ValueLayout)
{
	// Note: PRAGMA foreign_keys = ON is intentionally omitted. The schema declares
	// ON DELETE CASCADE on vals/groups, but ASDTool only writes to this file; the D3D12
	// runtime reads it after registration and owns any eviction/deletion. Cascades are
	// never triggered in our write path, so enforcing them adds overhead with no benefit.

	// Keep the schema, runtime handshake, metadata, and entries in one transaction.
	if (!SqlExec(DB, "BEGIN TRANSACTION"))
	{
		return false;
	}
	bool bCommitted = false;
	ON_SCOPE_EXIT
	{
		if (!bCommitted && !sqlite3_get_autocommit(DB) && !SqlExec(DB, "ROLLBACK"))
		{
			UE_LOGF(LogASDTool, Error, "WritePSDBEntries(Sql): ROLLBACK failed");
		}
	};

	// Both header pragmas are required for D3D12 to recognize the file as a PSDB.
	if (!SqlExec(DB, TCHAR_TO_UTF8(*FString::Printf(TEXT("PRAGMA user_version = %d"), kPsdbSqliteUserVersion))) ||
		!SqlExec(DB, TCHAR_TO_UTF8(*FString::Printf(TEXT("PRAGMA application_id = %d"), kPsdbSqliteApplicationId))) ||
		!SqlExec(DB, kPsdbTableSchemaSql) || !WritePSDBMetadataRowsSql(DB, Meta))
	{
		return false;
	}

	if (ValueLayout == EPSDBValueLayout::Grouped)
	{
		// Indexes after the rows keep their pages out of the value overflow chains.
		if (!WriteGroupedPSDBRows(DB, Entries) || !SqlExec(DB, kPsdbIndexSchemaSql) || !SqlExec(DB, "COMMIT"))
		{
			return false;
		}
		bCommitted = true;
		return true;
	}

	if (!SqlExec(DB, kPsdbIndexSchemaSql))
	{
		return false;
	}

	// INSERT OR IGNORE deduplicates keys, groupkeys, and vals. The groups table has no
	// unique index, so callers still supply distinct PSOs (DDC hits and worker shards).
	sqlite3_stmt* StmtInsKey = nullptr;
	sqlite3_stmt* StmtInsVal = nullptr;
	sqlite3_stmt* StmtInsGK  = nullptr;
	sqlite3_stmt* StmtInsGrp = nullptr;
	sqlite3_stmt* StmtSelKey = nullptr;
	sqlite3_stmt* StmtSelGK  = nullptr;

	const bool bPrepared =
		SqlPrepare(DB, "INSERT OR IGNORE INTO keys (key, last_accessed) VALUES (?, ?)",            &StmtInsKey) &&
		SqlPrepare(DB, "INSERT OR IGNORE INTO vals (keyid, type, value) VALUES (?, ?, ?)",         &StmtInsVal) &&
		SqlPrepare(DB, "INSERT OR IGNORE INTO groupkeys (key, version) VALUES (?, ?)",             &StmtInsGK ) &&
		SqlPrepare(DB, "INSERT OR IGNORE INTO groups (groupkeyid, valuekeyid) VALUES (?, ?)",      &StmtInsGrp) &&
		SqlPrepare(DB, "SELECT keyid FROM keys WHERE key = ?",                                     &StmtSelKey) &&
		SqlPrepare(DB, "SELECT keyid FROM groupkeys WHERE key = ?",                                &StmtSelGK );

	bool bOk = bPrepared;

	// Step an INSERT statement and fold its result into bOk. INSERT OR IGNORE returns
	// SQLITE_DONE even when a row is ignored on a unique-constraint hit, so legitimate dedup
	// does not trip this -- only a real runtime error (e.g. SQLITE_FULL, SQLITE_IOERR) does.
	auto StepInsert = [&bOk, DB](sqlite3_stmt* Stmt) -> bool
	{
		if (!bOk)
		{
			return false;
		}

		const int32 Rc = sqlite3_step(Stmt);
		if (Rc != SQLITE_DONE)
		{
			UE_LOGF(LogASDTool, Error,
				"WritePSDBEntries(Sql): sqlite3_step failed (rc=%d): %hs",
				Rc, sqlite3_errmsg(DB));
			bOk = false;
		}
		return bOk;
	};

	if (bOk)
	{
		for (const FPSDBEntry& Pso : Entries)
		{
			if (!bOk)
			{
				break;
			}
			TArray<int64, TInlineAllocator<4>> ValueKeyIds;
			ValueKeyIds.Reserve(Pso.ValueKeys.Num());

			for (int32 v = 0; v < Pso.ValueKeys.Num() && bOk; ++v)
			{
				sqlite3_reset(StmtInsKey);
				sqlite3_bind_blob  (StmtInsKey, 1, Pso.ValueKeys[v].GetData(), Pso.ValueKeys[v].Num(), SQLITE_STATIC);
				// Bind last_accessed to the current Unix timestamp (seconds since epoch) so newly
				// written entries don't look ancient and become immediate LRU eviction candidates.
				// The D3D12 runtime updates this column when it accesses entries; initial value just
				// needs to be in a plausible range. Time format assumed to be Unix seconds (standard
				// SQLite REAL convention) -- unverified against the D3D12 runtime writer.
				sqlite3_bind_double(StmtInsKey, 2, (double)FDateTime::UtcNow().ToUnixTimestamp());
				StepInsert(StmtInsKey);
				if (!bOk)
				{
					break;
				}

				sqlite3_reset(StmtSelKey);
				sqlite3_bind_blob(StmtSelKey, 1, Pso.ValueKeys[v].GetData(), Pso.ValueKeys[v].Num(), SQLITE_STATIC);
				int64 KeyId = 0;
				int32 SelectResult = sqlite3_step(StmtSelKey);
				if (SelectResult == SQLITE_ROW)
				{
					KeyId = sqlite3_column_int64(StmtSelKey, 0);
					SelectResult = sqlite3_step(StmtSelKey);
				}
				else
				{
					bOk = false;
				}
				sqlite3_reset(StmtSelKey);
				if (!bOk || SelectResult != SQLITE_DONE)
				{
					UE_LOGF(LogASDTool, Error,
						"WritePSDBEntries: SELECT after INSERT failed (rc=%d): %hs",
						SelectResult, sqlite3_errmsg(DB));
					bOk = false;
				}
				ValueKeyIds.Add(KeyId);

				if (bOk)
				{
					sqlite3_reset(StmtInsVal);
					sqlite3_bind_int64(StmtInsVal, 1, KeyId);
					sqlite3_bind_int  (StmtInsVal, 2, (int32)Pso.Types[v]);
					sqlite3_bind_blob (StmtInsVal, 3, Pso.Values[v].GetData(), Pso.Values[v].Num(), SQLITE_STATIC);
					StepInsert(StmtInsVal);
				}
			}

			if (!bOk)
			{
				break;
			}

			sqlite3_reset(StmtInsGK);
			sqlite3_bind_blob(StmtInsGK, 1, Pso.GroupKey.GetData(), Pso.GroupKey.Num(), SQLITE_STATIC);
			sqlite3_bind_int (StmtInsGK, 2, (int32)Pso.GroupVersion);
			StepInsert(StmtInsGK);
			if (!bOk)
			{
				break;
			}

			sqlite3_reset(StmtSelGK);
			sqlite3_bind_blob(StmtSelGK, 1, Pso.GroupKey.GetData(), Pso.GroupKey.Num(), SQLITE_STATIC);
			int64 GroupKeyId = 0;
			int32 SelectResult = sqlite3_step(StmtSelGK);
			if (SelectResult == SQLITE_ROW)
			{
				GroupKeyId = sqlite3_column_int64(StmtSelGK, 0);
				SelectResult = sqlite3_step(StmtSelGK);
			}
			else
			{
				bOk = false;
			}
			sqlite3_reset(StmtSelGK);
			if (!bOk || SelectResult != SQLITE_DONE)
			{
				UE_LOGF(LogASDTool, Error,
					"WritePSDBEntries: SELECT after INSERT on groupkeys failed (rc=%d): %hs",
					SelectResult, sqlite3_errmsg(DB));
				bOk = false;
			}

			for (const int64 ValKeyId : ValueKeyIds)
			{
				sqlite3_reset(StmtInsGrp);
				sqlite3_bind_int64(StmtInsGrp, 1, GroupKeyId);
				sqlite3_bind_int64(StmtInsGrp, 2, ValKeyId);
				StepInsert(StmtInsGrp);
				if (!bOk)
				{
					break;
				}
			}
		}
	}

	sqlite3_finalize(StmtInsKey);
	sqlite3_finalize(StmtInsVal);
	sqlite3_finalize(StmtInsGK);
	sqlite3_finalize(StmtInsGrp);
	sqlite3_finalize(StmtSelKey);
	sqlite3_finalize(StmtSelGK);

	if (!bOk || !SqlExec(DB, "COMMIT"))
	{
		return false;
	}
	bCommitted = true;
	return true;
}

static bool WritePSDBEntriesSql(
	const FString&              Path,
	const FPSDBMetadata&        Meta,
	TConstArrayView<FPSDBEntry> Entries,
	EPSDBValueLayout            ValueLayout)
{
	if (!TryInitializeSqlite())
	{
		return false;
	}
	if (!PreparePSDBOutputPath(Path))
	{
		return false;
	}
	sqlite3* DB = nullptr;
	if (sqlite3_open(TCHAR_TO_UTF8(*Path), &DB) != SQLITE_OK || !DB)
	{
		UE_LOGF(LogASDTool, Error, "WritePSDBEntries(Sql): sqlite3_open failed for write: %ls", *Path);
		if (DB)
		{
			sqlite3_close(DB);
		}
		return false;
	}
	ON_SCOPE_EXIT { sqlite3_close(DB); };

	if (!SqlExec(DB, "PRAGMA synchronous = OFF"))
	{
		return false;
	}
	const double T0 = FPlatformTime::Seconds();
	if (!WritePSDBEntriesToDb(DB, Meta, Entries, ValueLayout))
	{
		return false;
	}
	if (sqlite3_close(DB) != SQLITE_OK)
	{
		UE_LOGF(LogASDTool, Error, "WritePSDBEntries(Sql): cannot close output database: %hs", sqlite3_errmsg(DB));
		return false;
	}
	DB = nullptr;
	const double Elapsed = FPlatformTime::Seconds() - T0;
	UE_LOGF(LogASDTool, Display, "WritePSDBEntries(Sql): wrote %d PSO(s) in %.2fs to %ls",
		Entries.Num(), Elapsed, *FPaths::GetCleanFilename(Path));
	return true;
}

static bool GetPSDBImageSize(sqlite3* DB, int64& OutSize)
{
	sqlite3_stmt* Stmt = nullptr;
	if (!SqlPrepare(DB, "SELECT page_count, page_size FROM pragma_page_count, pragma_page_size", &Stmt))
	{
		return false;
	}
	const int32 StepResult = sqlite3_step(Stmt);
	const int64 PageCount = StepResult == SQLITE_ROW ? sqlite3_column_int64(Stmt, 0) : 0;
	const int64 PageSize = StepResult == SQLITE_ROW ? sqlite3_column_int64(Stmt, 1) : 0;
	const int32 EndResult = StepResult == SQLITE_ROW ? sqlite3_step(Stmt) : StepResult;
	sqlite3_finalize(Stmt);
	if (EndResult != SQLITE_DONE || PageCount <= 0 ||
		PageSize <= 0 || PageCount > TNumericLimits<int64>::Max() / PageSize)
	{
		UE_LOGF(LogASDTool, Error, "WritePSDBEntriesToMemory: cannot determine SQLite image size");
		return false;
	}
	OutSize = PageCount * PageSize;
	if (static_cast<uint64>(OutSize) > TNumericLimits<SIZE_T>::Max())
	{
		UE_LOGF(LogASDTool, Error, "WritePSDBEntriesToMemory: SQLite image exceeds addressable memory");
		return false;
	}
	return true;
}

// sqlite3_serialize cannot return images above SQLITE_MAX_ALLOCATION_SIZE: SQLite caps every
// single allocation at that size because it tracks allocation sizes as int internally. Payloads
// above the threshold are therefore built in a temporary file and loaded into engine memory,
// which has no such limit. The threshold leaves margin for SQLite page and index overhead, which
// the payload estimate does not count.
// A custom VFS backed by engine memory would avoid the disk round trip, but ideally all of this is
// replaced by the upcoming Agility SDK PSDB writer, which supports in-memory databases above
// 2 GiB out of the box.
static constexpr int64 MaxSqliteAllocationSize = 2147483391;
static constexpr int64 FileBackedPSDBPayloadThreshold = 1536ll * 1024 * 1024;

static int64 EstimatePSDBPayloadSize(TConstArrayView<FPSDBEntry> Entries)
{
	int64 PayloadSize = 0;
	for (const FPSDBEntry& Entry : Entries)
	{
		PayloadSize += Entry.GroupKey.Num();
		for (const TArray<uint8>& ValueKey : Entry.ValueKeys)
		{
			PayloadSize += ValueKey.Num();
		}
		for (const TArray<uint8>& Value : Entry.Values)
		{
			PayloadSize += Value.Num();
		}
	}
	return PayloadSize;
}

static bool WritePSDBEntriesViaFile(
	const FPSDBMetadata&        Meta,
	TConstArrayView<FPSDBEntry> Entries,
	const FString&              TempDirectory,
	int64                       PayloadSize,
	EPSDBValueLayout            ValueLayout,
	TArray64<uint8>&            OutPSDBBytes)
{
	if (TempDirectory.IsEmpty())
	{
		UE_LOGF(LogASDTool, Error, "WritePSDBEntriesToMemory: no temporary directory for large PSDB (payload %lld bytes)", PayloadSize);
		return false;
	}

	// Delete the image right away instead of leaving a multi-GB file until the run cleans up its temp root.
	const FString TempPath = TempDirectory / TEXT("image.psdb");
	ON_SCOPE_EXIT
	{
		const FString JournalPath = TempPath + TEXT("-journal");
		for (const FString& Path : { TempPath, JournalPath })
		{
			if (FPaths::FileExists(Path) && !IFileManager::Get().Delete(*Path))
			{
				UE_LOGF(LogASDTool, Warning, "Cannot remove large PSDB temporary file: %ls", *Path);
			}
		}
	};

	if (!WritePSDBEntriesSql(TempPath, Meta, Entries, ValueLayout))
	{
		return false;
	}
	if (!FFileHelper::LoadFileToArray(OutPSDBBytes, *TempPath))
	{
		UE_LOGF(LogASDTool, Error, "Cannot read large PSDB image: %ls", *TempPath);
		OutPSDBBytes.Reset();
		return false;
	}
	UE_LOGF(LogASDTool, Display, "Serialized large PSDB via temporary file (payload %lld bytes, image %lld bytes)",
		PayloadSize, OutPSDBBytes.Num());
	return true;
}

bool WritePSDBEntriesToMemory(
	const FPSDBMetadata&            Meta,
	TConstArrayView<FPSDBEntry>     Entries,
	const FString&                  TempDirectory,
	TArray64<uint8>&                OutPSDBBytes,
	EPSDBValueLayout                ValueLayout)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WritePSDBEntriesToMemory);

	OutPSDBBytes.Reset();
	if (!ValidatePSDBEntryShapes(Entries))
	{
		return false;
	}
	if (!TryInitializeSqlite())
	{
		return false;
	}

	const int64 PayloadSize = EstimatePSDBPayloadSize(Entries);
	if (PayloadSize > FileBackedPSDBPayloadThreshold)
	{
		return WritePSDBEntriesViaFile(Meta, Entries, TempDirectory, PayloadSize, ValueLayout, OutPSDBBytes);
	}

	sqlite3* DB = nullptr;
	if (sqlite3_open(":memory:", &DB) != SQLITE_OK || !DB)
	{
		UE_LOGF(LogASDTool, Error, "WritePSDBEntriesToMemory: sqlite3_open failed");
		if (DB)
		{
			sqlite3_close(DB);
		}
		return false;
	}
	ON_SCOPE_EXIT
	{
		if (DB)
		{
			sqlite3_close(DB);
		}
	};

	if (!SqlExec(DB, "PRAGMA journal_mode = DELETE") ||
		!WritePSDBEntriesToDb(DB, Meta, Entries, ValueLayout))
	{
		return false;
	}

	int64 ImageSize = 0;
	if (!GetPSDBImageSize(DB, ImageSize))
	{
		return false;
	}
	if (ImageSize > MaxSqliteAllocationSize)
	{
		UE_LOGF(LogASDTool, Error,
			"WritePSDBEntriesToMemory: image (%lld bytes) exceeds the SQLite allocation limit although the payload (%lld bytes) is below the file-backed threshold",
			ImageSize, PayloadSize);
		return false;
	}

	sqlite3_int64 Size = 0;
	unsigned char* Serialized = sqlite3_serialize(DB, "main", &Size, 0);
	ON_SCOPE_EXIT { sqlite3_free(Serialized); };
	if (!Serialized || Size != ImageSize)
	{
		UE_LOGF(LogASDTool, Error, "WritePSDBEntriesToMemory: sqlite3_serialize failed or returned an unexpected image size");
		return false;
	}
	OutPSDBBytes.SetNumUninitialized(Size);
	FMemory::Memcpy(OutPSDBBytes.GetData(), Serialized, static_cast<SIZE_T>(Size));
	if (sqlite3_close(DB) != SQLITE_OK)
	{
		OutPSDBBytes.Reset();
		return false;
	}
	DB = nullptr;
	return true;
}

static bool CheckpointPSDBJournal(sqlite3* DB, FString& OutError)
{
	int LogFrames = -1;
	int CheckpointedFrames = -1;
	const int32 Result = sqlite3_wal_checkpoint_v2(DB, "main", SQLITE_CHECKPOINT_TRUNCATE, &LogFrames, &CheckpointedFrames);
	if (Result != SQLITE_OK || LogFrames != CheckpointedFrames || LogFrames > 0)
	{
		OutError = FString::Printf(TEXT("WAL checkpoint incomplete (rc=%d, log=%d, checkpointed=%d): %hs"),
			Result, LogFrames, CheckpointedFrames, sqlite3_errmsg(DB));
		return false;
	}

	sqlite3_stmt* Stmt = nullptr;
	if (!SqlPrepare(DB, "PRAGMA journal_mode = DELETE", &Stmt))
	{
		OutError = FString::Printf(TEXT("Cannot change journal mode: %hs"), sqlite3_errmsg(DB));
		return false;
	}
	ON_SCOPE_EXIT { sqlite3_finalize(Stmt); };
	const int32 StepResult = sqlite3_step(Stmt);
	const unsigned char* Mode = StepResult == SQLITE_ROW ? sqlite3_column_text(Stmt, 0) : nullptr;
	if (!Mode || FCStringAnsi::Stricmp(reinterpret_cast<const char*>(Mode), "delete") != 0 ||
		sqlite3_step(Stmt) != SQLITE_DONE)
	{
		OutError = TEXT("PSDB did not switch to DELETE journal mode; close all compiler connections before finalizing");
		return false;
	}
	return true;
}

// Only inspect the header and image dimensions, not every B-tree page. SQLite validates
// schema and accessed pages below; this boundary does not perform a full integrity scan.
static bool ValidateStandalonePSDBHeader(TConstArrayView64<uint8> Header, int64 ImageSize, FString& OutError)
{
	if (Header.Num() < 100 || FMemory::Memcmp(Header.GetData(), "SQLite format 3\0", 16) != 0)
	{
		OutError = TEXT("Missing or invalid SQLite header");
		return false;
	}
	if (Header[18] != 1 || Header[19] != 1)
	{
		OutError = TEXT("PSDB is not a standalone rollback-mode image; WAL images must be finalized by the producer");
		return false;
	}
	const int64 EncodedPageSize = (int64(Header[16]) << 8) | Header[17];
	const int64 PageSize = EncodedPageSize == 1 ? 65536 : EncodedPageSize;
	const uint32 PageCount = (uint32(Header[28]) << 24) | (uint32(Header[29]) << 16) |
		(uint32(Header[30]) << 8) | Header[31];
	if (PageSize < 512 || PageSize > 65536 || (PageSize & (PageSize - 1)) != 0 ||
		ImageSize < PageSize || ImageSize % PageSize != 0 ||
		(PageCount != 0 && int64(PageCount) != ImageSize / PageSize))
	{
		OutError = TEXT("Invalid or truncated SQLite image dimensions");
		return false;
	}
	return true;
}

static bool ReadPSDBMetadataRowsSql(sqlite3* DB, FPSDBMetadata& OutMeta)
{
	OutMeta = FPSDBMetadata{};

	bool bGotCompilerRow = false;
	bool bGotAppRow      = false;
	bool bReadOk         = true;

	{
		sqlite3_stmt* Stmt = nullptr;
		if (SqlPrepare(DB, "SELECT abi, version, family FROM compiler_id WHERE id=0", &Stmt))
		{
			const int32 StepResult = sqlite3_step(Stmt);
			if (StepResult == SQLITE_ROW)
			{
				bGotCompilerRow = true;
				OutMeta.Abi             = (uint64)sqlite3_column_int64(Stmt, 0);
				OutMeta.CompilerVersion = (uint64)sqlite3_column_int64(Stmt, 1);
				const unsigned char* Fam = sqlite3_column_text(Stmt, 2);
				if (Fam)
				{
					OutMeta.Family = UTF8_TO_TCHAR((const char*)Fam);
				}
			}
			else if (StepResult != SQLITE_DONE)
			{
				bReadOk = false;
				UE_LOGF(LogASDTool, Error, "ReadPSDBMetadata: compiler_id query failed (rc=%d): %hs", StepResult, sqlite3_errmsg(DB));
			}
			sqlite3_finalize(Stmt);
		}
	}

	{
		sqlite3_stmt* Stmt = nullptr;
		if (SqlPrepare(DB,
			"SELECT exe_path, app_name, engine_name, app_version, engine_version, app_profile_version "
			"FROM app_id WHERE id=0",
			&Stmt))
		{
			const int32 StepResult = sqlite3_step(Stmt);
			if (StepResult == SQLITE_ROW)
			{
				bGotAppRow = true;
				const unsigned char* Exe    = sqlite3_column_text(Stmt, 0);
				const unsigned char* App    = sqlite3_column_text(Stmt, 1);
				const unsigned char* Engine = sqlite3_column_text(Stmt, 2);
				if (Exe)
				{
					OutMeta.ExeFilename = UTF8_TO_TCHAR((const char*)Exe);
				}
				if (App)
				{
					OutMeta.AppName = UTF8_TO_TCHAR((const char*)App);
				}
				if (Engine)
				{
					OutMeta.EngineName = UTF8_TO_TCHAR((const char*)Engine);
				}
				OutMeta.AppVersion        = (uint64)sqlite3_column_int64(Stmt, 3);
				OutMeta.EngineVersion     = (uint64)sqlite3_column_int64(Stmt, 4);
				OutMeta.AppProfileVersion = (uint64)sqlite3_column_int64(Stmt, 5);
			}
			else if (StepResult != SQLITE_DONE)
			{
				bReadOk = false;
				UE_LOGF(LogASDTool, Error, "ReadPSDBMetadata: app_id query failed (rc=%d): %hs", StepResult, sqlite3_errmsg(DB));
			}
			sqlite3_finalize(Stmt);
		}
	}

	// Both rows are required for a complete metadata read. Return the honest result; the
	// shard-read path treats job metadata as canonical regardless of this.
	return bReadOk && bGotCompilerRow && bGotAppRow;
}

bool FinalizeCompiledPSDB(const FString& Path, FString& OutError)
{
	OutError.Reset();
	if (Path.IsEmpty() || IFileManager::Get().FileSize(*Path) <= 0)
	{
		OutError = FString::Printf(TEXT("Missing or empty compiled PSDB: %s"), *Path);
		return false;
	}

	if (!TryInitializeSqlite())
	{
		OutError = TEXT("Cannot initialize SQLite to finalize compiled PSDB");
		return false;
	}
	sqlite3* DB = nullptr;
	ON_SCOPE_EXIT
	{
		if (DB)
		{
			sqlite3_close(DB);
		}
	};
	if (sqlite3_open_v2(TCHAR_TO_UTF8(*Path), &DB, SQLITE_OPEN_READWRITE, nullptr) != SQLITE_OK || !DB)
	{
		OutError = FString::Printf(TEXT("Cannot open compiled PSDB for finalization: %s"), *Path);
		return false;
	}

	// Read first so SQLite opens any existing WAL before checkpointing. Metadata and
	// bounded table probes validate the artifact without scanning all shader blobs.
	FPSDBMetadata Metadata;
	if (!ReadPSDBMetadataRowsSql(DB, Metadata))
	{
		OutError = FString::Printf(TEXT("Invalid PSDB metadata in %s: %hs"), *Path, sqlite3_errmsg(DB));
		return false;
	}
	const char* Queries[] =
	{
		"SELECT keyid, key, version FROM groupkeys LIMIT 1",
		"SELECT groupkeyid, valuekeyid FROM groups LIMIT 1",
		"SELECT keyid, key, last_accessed FROM keys LIMIT 1",
		"SELECT keyid, type, length(value) FROM vals LIMIT 1"
	};
	for (const char* Query : Queries)
	{
		sqlite3_stmt* Stmt = nullptr;
		if (!SqlPrepare(DB, Query, &Stmt))
		{
			OutError = FString::Printf(TEXT("Invalid PSDB schema in %s: %hs"), *Path, sqlite3_errmsg(DB));
			return false;
		}
		const int32 Result = sqlite3_step(Stmt);
		sqlite3_finalize(Stmt);
		if (Result != SQLITE_ROW && Result != SQLITE_DONE)
		{
			OutError = FString::Printf(TEXT("Unreadable PSDB table in %s (rc=%d): %hs"), *Path, Result, sqlite3_errmsg(DB));
			return false;
		}
	}
	if (!CheckpointPSDBJournal(DB, OutError))
	{
		OutError = FString::Printf(TEXT("%s: %s"), *Path, *OutError);
		return false;
	}
	const int32 CloseResult = sqlite3_close(DB);
	if (CloseResult != SQLITE_OK)
	{
		OutError = FString::Printf(TEXT("Cannot close finalized PSDB %s (rc=%d)"), *Path, CloseResult);
		return false;
	}
	DB = nullptr;

	TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Path));
	if (!Reader || Reader->TotalSize() < 100)
	{
		OutError = FString::Printf(TEXT("Missing or truncated finalized PSDB: %s"), *Path);
		return false;
	}
	const int64 ImageSize = Reader->TotalSize();
	uint8 Header[100];
	Reader->Serialize(Header, sizeof(Header));
	const bool bClosed = Reader->Close();
	if (!bClosed || Reader->IsError())
	{
		OutError = FString::Printf(TEXT("Cannot read finalized PSDB header: %s"), *Path);
		return false;
	}
	if (!ValidateStandalonePSDBHeader(Header, ImageSize, OutError))
	{
		OutError = FString::Printf(TEXT("Invalid finalized PSDB %s: %s"), *Path, *OutError);
		return false;
	}
	if (IFileManager::Get().FileSize(*(Path + TEXT("-wal"))) > 0 ||
		IFileManager::Get().FileSize(*(Path + TEXT("-journal"))) > 0)
	{
		OutError = FString::Printf(TEXT("Finalized PSDB still has journal data: %s"), *Path);
		return false;
	}
	return true;
}

static bool ReadPSDBEntriesFromDb(
	sqlite3*              DB,
	FPSDBMetadata&        OutMeta,
	TArray<FPSDBEntry>&   OutEntries)
{
	OutEntries.Reset();

	if (!ReadPSDBMetadataRowsSql(DB, OutMeta))
	{
		// Non-fatal: entries are still read below. Shard merges treat job metadata as canonical,
		// but a missing compiler_id/app_id row is worth surfacing.
		UE_LOGF(LogASDTool, Warning, "ReadPSDBEntries(Sql): incomplete metadata");
	}

	const double T0 = FPlatformTime::Seconds();

	// Single JOIN, one row per (groupkey, value); consecutive same-groupkey rows assemble
	// into one FPSDBEntry. ~73 MB/s for compute on testbed (~5x faster than the API read).
	const char* SQL =
		"SELECT gk.keyid, gk.key, gk.version, k.key, v.type, v.value "
		"FROM groupkeys gk "
		"JOIN groups g ON g.groupkeyid = gk.keyid "
		"JOIN keys   k ON k.keyid       = g.valuekeyid "
		"JOIN vals   v ON v.keyid       = k.keyid "
		"ORDER BY gk.keyid";

	sqlite3_stmt* Stmt = nullptr;
	if (!SqlPrepare(DB, SQL, &Stmt))
	{
		return false;
	}

	int64 LastGroupKeyId = -1;
	FPSDBEntry* CurEntry = nullptr;

	int32 StepResult = SQLITE_ROW;
	while ((StepResult = sqlite3_step(Stmt)) == SQLITE_ROW)
	{
		const int64 GroupKeyId = sqlite3_column_int64(Stmt, 0);
		if (CurEntry == nullptr || GroupKeyId != LastGroupKeyId)
		{
			CurEntry = &OutEntries.AddDefaulted_GetRef();
			LastGroupKeyId = GroupKeyId;

			const void* GkBlob = sqlite3_column_blob (Stmt, 1);
			const int32 GkSize = sqlite3_column_bytes(Stmt, 1);
			CurEntry->GroupVersion = (uint32)sqlite3_column_int(Stmt, 2);
			if (GkBlob && GkSize > 0)
			{
				CurEntry->GroupKey.SetNumUninitialized(GkSize);
				FMemory::Memcpy(CurEntry->GroupKey.GetData(), GkBlob, GkSize);
			}
		}

		const void* VkBlob  = sqlite3_column_blob (Stmt, 3);
		const int32 VkSize  = sqlite3_column_bytes(Stmt, 3);
		const int32 Type    = sqlite3_column_int  (Stmt, 4);
		const void* ValBlob = sqlite3_column_blob (Stmt, 5);
		const int32 ValSize = sqlite3_column_bytes(Stmt, 5);

		TArray<uint8>& ValueKey = CurEntry->ValueKeys.AddDefaulted_GetRef();
		if (VkBlob && VkSize > 0)
		{
			ValueKey.SetNumUninitialized(VkSize);
			FMemory::Memcpy(ValueKey.GetData(), VkBlob, VkSize);
		}

		CurEntry->Types.Add((D3D12_COMPILER_VALUE_TYPE)Type);

		TArray<uint8>& Value = CurEntry->Values.AddDefaulted_GetRef();
		if (ValBlob && ValSize > 0)
		{
			Value.SetNumUninitialized(ValSize);
			FMemory::Memcpy(Value.GetData(), ValBlob, ValSize);
		}
	}

	sqlite3_finalize(Stmt);
	if (StepResult != SQLITE_DONE)
	{
		UE_LOGF(LogASDTool, Error,
			"ReadPSDBEntries(Sql): sqlite3_step failed (rc=%d)", StepResult);
		OutEntries.Reset();
		return false;
	}

	const double Elapsed = FPlatformTime::Seconds() - T0;
	UE_LOGF(LogASDTool, Verbose, "ReadPSDBEntries(Sql): read %d PSO(s) in %.2fs",
		OutEntries.Num(), Elapsed);
	return true;
}

static bool ReadPSDBEntriesSql(
	const FString&        Path,
	FPSDBMetadata&        OutMeta,
	TArray<FPSDBEntry>&   OutEntries)
{
	OutEntries.Reset();
	if (!TryInitializeSqlite())
	{
		return false;
	}

	sqlite3* DB = nullptr;
	if (sqlite3_open_v2(TCHAR_TO_UTF8(*Path), &DB, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK || !DB)
	{
		UE_LOGF(LogASDTool, Error, "ReadPSDBEntries(Sql): sqlite3_open_v2 (RO) failed: %ls", *Path);
		if (DB)
		{
			sqlite3_close(DB);
		}
		return false;
	}
	ON_SCOPE_EXIT { sqlite3_close(DB); };
	return ReadPSDBEntriesFromDb(DB, OutMeta, OutEntries);
}

bool ReadPSDBEntriesFromMemory(
	TConstArrayView64<uint8>        PSDBBytes,
	FPSDBMetadata&                  OutMeta,
	TArray<FPSDBEntry>&             OutEntries)
{
	OutEntries.Reset();
	FString HeaderError;
	if (!ValidateStandalonePSDBHeader(PSDBBytes, PSDBBytes.Num(), HeaderError))
	{
		UE_LOGF(LogASDTool, Error, "ReadPSDBEntriesFromMemory: %ls", *HeaderError);
		return false;
	}

	if (!TryInitializeSqlite())
	{
		return false;
	}
	sqlite3* DB = nullptr;
	if (sqlite3_open(":memory:", &DB) != SQLITE_OK || !DB)
	{
		UE_LOGF(LogASDTool, Error, "ReadPSDBEntriesFromMemory: sqlite3_open failed");
		if (DB)
		{
			sqlite3_close(DB);
		}
		return false;
	}

	// Borrow the caller's image to avoid SQLite's below-2-GiB allocation limit.
	// READONLY forbids mutation despite the API's mutable pointer type. No FREEONCLOSE
	// or RESIZEABLE: the caller owns the bytes until this synchronous call closes DB,
	// and ReadPSDBEntriesFromDb copies every returned row into owned entry storage.
	const int64 Size = PSDBBytes.Num();
	const int32 Result = sqlite3_deserialize(
		DB,
		"main",
		const_cast<uint8*>(PSDBBytes.GetData()),
		Size,
		Size,
		SQLITE_DESERIALIZE_READONLY);
	if (Result != SQLITE_OK)
	{
		UE_LOGF(LogASDTool, Error,
			"ReadPSDBEntriesFromMemory: sqlite3_deserialize failed (rc=%d): %hs",
			Result, sqlite3_errmsg(DB));
		sqlite3_close(DB);
		return false;
	}

	ON_SCOPE_EXIT { sqlite3_close(DB); };
	return ReadPSDBEntriesFromDb(DB, OutMeta, OutEntries);
}

// ================================================================================================
// D3D12 (IHV API) backend
//
// Streamlined into single function bodies -- no Open/SetMeta/Close lifecycle. Each call opens
// the compiler DLL, creates the factory, looks up the adapter family, creates the cache session,
// performs the operation, and tears everything down on the way out.
//
// Read is NOT supported (no group enumeration in the IHV API); returns false + logs.
// ================================================================================================

static bool WritePSDBEntriesD3D12(
	const FString&              Path,
	const FPSDBMetadata&        /*Meta*/,
	TConstArrayView<FPSDBEntry> Entries,
	const FPSDBD3D12Config&     Cfg)
{
	// Fresh file -- the IHV API creates the PSDB on first Store*. AppDesc validation only
	// fires when re-opening an existing file.
	if (!PreparePSDBOutputPath(Path))
	{
		return false;
	}

	HMODULE Module = LoadLibrary(*Cfg.CompilerDllPath);
	if (!Module)
	{
		UE_LOGF(LogASDTool, Error, "WritePSDBEntries(D3D12): LoadLibrary failed: %ls", *Cfg.CompilerDllPath);
		return false;
	}
	ON_SCOPE_EXIT { FreeLibrary(Module); };

	auto* CreateFn = reinterpret_cast<PFN_D3D12_COMPILER_CREATE_FACTORY>(
		reinterpret_cast<void*>(GetProcAddress(Module, "D3D12CompilerCreateFactory")));
	if (!CreateFn)
	{
		UE_LOGF(LogASDTool, Error, "WritePSDBEntries(D3D12): D3D12CompilerCreateFactory not exported");
		return false;
	}

	ID3D12CompilerFactory* Factory = nullptr;
	HRESULT Hr = CreateFn(*Cfg.PluginDllPath, IID_PPV_ARGS(&Factory));
	if (FAILED(Hr) || !Factory)
	{
		UE_LOGF(LogASDTool, Error, "WritePSDBEntries(D3D12): CreateFactory failed: 0x%08X", Hr);
		return false;
	}
	ON_SCOPE_EXIT { Factory->Release(); };

	UINT FamilyIndex = UINT_MAX;
	for (UINT i = 0; ; ++i)
	{
		D3D12_ADAPTER_FAMILY F = {};
		if (FAILED(Factory->EnumerateAdapterFamilies(i, &F)))
		{
			break;
		}
		if (FString(F.szAdapterFamily) == Cfg.AdapterFamilyName)
		{
			FamilyIndex = i;
			break;
		}
	}
	if (FamilyIndex == UINT_MAX)
	{
		UE_LOGF(LogASDTool, Error, "WritePSDBEntries(D3D12): adapter family '%ls' not found in plugin '%ls'",
			*Cfg.AdapterFamilyName, *Cfg.PluginDllPath);
		return false;
	}

	D3D12_COMPILER_TARGET Target = {};
	Target.AdapterFamilyIndex = FamilyIndex;
	Target.ABIVersion         = Cfg.ABIVersion;

	D3D12_COMPILER_DATABASE_PATH DbPath = {};
	DbPath.Types = D3D12_COMPILER_VALUE_TYPE_FLAGS_OBJECT_CODE | D3D12_COMPILER_VALUE_TYPE_FLAGS_METADATA;
	DbPath.pPath = *Path;

	ID3D12CompilerCacheSession* Session = nullptr;
	Hr = Factory->CreateCompilerCacheSession(&DbPath, /*NumPaths=*/1, &Target, &Cfg.AppDesc, IID_PPV_ARGS(&Session));
	if (FAILED(Hr) || !Session)
	{
		UE_LOGF(LogASDTool, Error, "WritePSDBEntries(D3D12): CreateCompilerCacheSession failed: 0x%08X (%ls)",
			Hr, *Path);
		return false;
	}
	ON_SCOPE_EXIT { Session->Release(); };

	const double T0 = FPlatformTime::Seconds();

	bool bAllStored = true;

	for (const FPSDBEntry& Pso : Entries)
	{
		// Value keys go in verbatim -- the API does not rehash on Store (verified by
		// VerifyCacheAPI roundtrip).
		for (int32 v = 0; v < Pso.ValueKeys.Num(); ++v)
		{
			D3D12_COMPILER_CACHE_VALUE_KEY VK = {};
			VK.pKey    = Pso.ValueKeys[v].GetData();
			VK.KeySize = Pso.ValueKeys[v].Num();

			D3D12_COMPILER_CACHE_TYPED_CONST_VALUE Typed = {};
			Typed.Type            = Pso.Types[v];
			Typed.Value.pValue    = Pso.Values[v].GetData();
			Typed.Value.ValueSize = Pso.Values[v].Num();

			Hr = Session->StoreValue(&VK, &Typed, /*NumTypedValues=*/1);
			if (FAILED(Hr))
			{
				UE_LOGF(LogASDTool, Warning, "WritePSDBEntries(D3D12): StoreValue failed: 0x%08X", Hr);
				bAllStored = false;
			}
		}

		TArray<D3D12_COMPILER_CACHE_VALUE_KEY, TInlineAllocator<4>> VKArr;
		VKArr.Reserve(Pso.ValueKeys.Num());
		for (const TArray<uint8>& Bytes : Pso.ValueKeys)
		{
			D3D12_COMPILER_CACHE_VALUE_KEY VK = {};
			VK.pKey    = Bytes.GetData();
			VK.KeySize = Bytes.Num();
			VKArr.Add(VK);
		}

		D3D12_COMPILER_CACHE_GROUP_KEY GK = {};
		GK.pKey    = Pso.GroupKey.GetData();
		GK.KeySize = Pso.GroupKey.Num();

		Hr = Session->StoreGroupValueKeys(&GK, Pso.GroupVersion, VKArr.GetData(), VKArr.Num());
		if (FAILED(Hr))
		{
			UE_LOGF(LogASDTool, Warning, "WritePSDBEntries(D3D12): StoreGroupValueKeys failed: 0x%08X", Hr);
			bAllStored = false;
		}
	}

	if (!bAllStored)
	{
		return false;
	}
	const double Elapsed = FPlatformTime::Seconds() - T0;
	UE_LOGF(LogASDTool, Display, "WritePSDBEntries(D3D12): wrote %d PSO(s) in %.2fs to %ls",
		Entries.Num(), Elapsed, *FPaths::GetCleanFilename(Path));
	return bAllStored;
}

// ================================================================================================
// Public dispatchers
// ================================================================================================

bool WritePSDBEntries(
	const FString&                Path,
	EPSDBBackend                  Backend,
	const FPSDBMetadata&          Meta,
	TConstArrayView<FPSDBEntry>   Entries,
	const FPSDBD3D12Config*       D3D12Config)
{
	// Reject malformed parallel arrays before either backend can touch the output.
	if (!ValidatePSDBEntryShapes(Entries))
	{
		return false;
	}
	switch (Backend)
	{
	case EPSDBBackend::Sql:
		return WritePSDBEntriesSql(Path, Meta, Entries, EPSDBValueLayout::InsertionOrder);

	case EPSDBBackend::D3D12:
		if (!D3D12Config)
		{
			UE_LOGF(LogASDTool, Error, "WritePSDBEntries: Backend=D3D12 requires a non-null FPSDBD3D12Config.");
			return false;
		}
		return WritePSDBEntriesD3D12(Path, Meta, Entries, *D3D12Config);
	}

	checkNoEntry();
	return false;
}

bool ReadPSDBEntries(
	const FString&        Path,
	EPSDBBackend          Backend,
	FPSDBMetadata&        OutMeta,
	TArray<FPSDBEntry>&   OutEntries)
{
	switch (Backend)
	{
	case EPSDBBackend::Sql:
		return ReadPSDBEntriesSql(Path, OutMeta, OutEntries);

	case EPSDBBackend::D3D12:
		// IHV API has no group enumeration. Callers that need to read PSDB contents must pass
		// Backend=Sql.
		UE_LOGF(LogASDTool, Warning,
			"ReadPSDBEntries: Backend=D3D12 is not supported (IHV API has no group enumeration). "
			"Pass Backend=Sql for read operations. (%ls)",
			*Path);
		return false;
	}

	checkNoEntry();
	return false;
}

bool ReadPSDBGroupKeys(const FString& Path, TArray<TArray<uint8>>& OutGroupKeys)
{
	OutGroupKeys.Reset();
	if (!TryInitializeSqlite())
	{
		return false;
	}

	sqlite3* DB = nullptr;
	ON_SCOPE_EXIT
	{
		if (DB)
		{
			sqlite3_close(DB);
		}
	};
	if (sqlite3_open_v2(TCHAR_TO_UTF8(*Path), &DB, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK || !DB)
	{
		UE_LOGF(LogASDTool, Error, "ReadPSDBGroupKeys: sqlite3_open_v2 (RO) failed: %ls", *Path);
		return false;
	}

	// Same joins as ReadPSDBEntriesFromDb, so a key is listed exactly when that read would
	// return an entry for it.
	sqlite3_stmt* Stmt = nullptr;
	ON_SCOPE_EXIT
	{
		sqlite3_finalize(Stmt);
	};
	if (!SqlPrepare(DB,
		"SELECT DISTINCT gk.key "
		"FROM groupkeys gk "
		"JOIN groups g ON g.groupkeyid = gk.keyid "
		"JOIN keys   k ON k.keyid       = g.valuekeyid "
		"JOIN vals   v ON v.keyid       = k.keyid",
		&Stmt))
	{
		return false;
	}

	int32 StepResult = SQLITE_ROW;
	while ((StepResult = sqlite3_step(Stmt)) == SQLITE_ROW)
	{
		const void* KeyBlob = sqlite3_column_blob(Stmt, 0);
		const int32 KeySize = sqlite3_column_bytes(Stmt, 0);
		TArray<uint8>& Key = OutGroupKeys.AddDefaulted_GetRef();
		if (KeyBlob && KeySize > 0)
		{
			Key.Append(static_cast<const uint8*>(KeyBlob), KeySize);
		}
	}
	if (StepResult != SQLITE_DONE)
	{
		UE_LOGF(LogASDTool, Error, "ReadPSDBGroupKeys: sqlite3_step failed (rc=%d): %ls", StepResult, *Path);
		OutGroupKeys.Reset();
		return false;
	}
	return true;
}

bool ReadPSDBMetadata(const FString& Path, FPSDBMetadata& OutMeta)
{
	if (!TryInitializeSqlite())
	{
		return false;
	}

	sqlite3* DB = nullptr;
	if (sqlite3_open_v2(TCHAR_TO_UTF8(*Path), &DB, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK || !DB)
	{
		UE_LOGF(LogASDTool, Error, "ReadPSDBMetadata: sqlite3_open_v2 (RO) failed: %ls", *Path);
		if (DB)
		{
			sqlite3_close(DB);
		}
		return false;
	}
	ON_SCOPE_EXIT { sqlite3_close(DB); };

	return ReadPSDBMetadataRowsSql(DB, OutMeta);
}

} // namespace ASDTool
