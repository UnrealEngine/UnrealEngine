// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AutomatedTestResults.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "Templates/UniquePtr.h"

#include "AutomationPassJournal.generated.h"

class FJsonObject;

/** One test the pass intends to run, as laid out by the journal header. */
USTRUCT()
struct FAutomationPassJournalPlannedTest
{
	GENERATED_BODY()

	UPROPERTY()
	FString TestDisplayName;

	UPROPERTY()
	FString FullTestPath;

	UPROPERTY()
	TArray<FString> Tags;
};

/** The first record of a pass journal: everything a reader needs before the first event. Written again on each relaunch; readers merge. */
USTRUCT()
struct FAutomationPassJournalHeader
{
	GENERATED_BODY()

	UPROPERTY()
	int32 FormatVersion = 1;

	UPROPERTY()
	FDateTime StartedOn = FDateTime(0);

	UPROPERTY()
	FString ReportExportPath;

	/** The pass this journal records: the same in every header of one journal and in the journalPassId of every index.json rendered from it. */
	UPROPERTY()
	FString PassId;

	UPROPERTY()
	TArray<FAutomationDeviceInfo> Devices;

	UPROPERTY()
	TArray<FAutomationPassJournalPlannedTest> PlannedTests;
};

/** A test is in flight: appended before the request goes to its worker(s). */
USTRUCT()
struct FAutomationPassJournalTestStarted
{
	GENERATED_BODY()

	UPROPERTY()
	FString FullTestPath;

	UPROPERTY()
	TArray<FString> DeviceInstance;

	UPROPERTY()
	FDateTime DateTime = FDateTime(0);
};

/** Screenshot comparison files were exported under the report path. */
USTRUCT()
struct FAutomationPassJournalComparisonExport
{
	GENERATED_BODY()

	UPROPERTY()
	FString Directory;
};

/** A full report was rendered from the journal; records up to Seq are reflected in that file. */
USTRUCT()
struct FAutomationPassJournalSnapshot
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Seq = 0;

	UPROPERTY()
	FString File;
};

/**
 * Append-only record of a test pass: one JSON object per line in <ReportExportPath>/report.events.jsonl, appended per event with no
 * buffer in this process and synced to disk when the journal closes.
 * Each line is {"type": T, "seq": N, T: payload}; payload keys use the same casing as index.json. Readers fold the lines in order,
 * take only the number and pass total from unknown types and drop a torn last line. The journal is the source of truth for a pass;
 * index.json is rendered from it. Readers stream the file one line at a time, so its size is not bounded by the reader.
 *
 * Invariants every writer and reader of the report directory keeps, here and in Gauntlet's UnrealAutomationPassJournal:
 *  1. The journal is the record of one pass. A fresh pass clears the directory's pass state (ClearPassState) before it writes its header.
 *     A pass that continues from a snapshot alone keeps that snapshot and its identity (a snapshot that carries none is rendered again
 *     with the journal's new id, naming no record, before the journal opens), so the snapshot is a base for the new journal from its first
 *     record, and the journal a pass start finds is set aside, not deleted; one that cannot be moved stays, and the pass runs without a
 *     journal rather than open over it, until a render of that pass sets the file aside or removes it. Before the first test, a resumed
 *     pass writes into the journal
 *     every test whose result (state, entries, artifacts) differs from what the journal alone holds, so the journal says what the pass
 *     knows. A new journal numbers its records above whatever index.json names when it starts, so no reader can take that snapshot for a
 *     newer record of the new journal, and a fold counts missing numbers from its first header, not from one.
 *  2. Every header of one journal carries the same passId, and every index.json rendered from it carries that id as journalPassId.
 *     A snapshot whose id differs from the journal's is another pass's and is never a base for a resume; one that carries no id was
 *     rendered by no journal and pairs with none, so a leftover a fresh pass could not remove stays out. A journal with no readable header
 *     pairs with no snapshot: a reader then takes the snapshot alone.
 *  3. index.json names the record it was rendered at (journalSeq). A reader starts from the newest snapshot of this pass and replays only
 *     the records numbered above it: a record the snapshot covers need not be in the file; one lost after it is counted and logged.
 *  4. A writer takes a sequence number even when its write fails, so numbers never repeat and a lost record leaves a gap, never an overlap.
 *  5. index.json is a cache. A reader that finds it absent, unreadable or foreign folds the whole journal and renders it again; it is
 *     replaced by a temp file and a rename (a rename a crash cut short is finished by the next reader), and written in place only as a last
 *     resort when that replacement failed, so it is whole or absent, or torn by that last write or by a temp write a crash cut short,
 *     which reads as absent. A snapshot the harness rendered while it could not read the journal is replayed over like
 *     any other: the records above its number restore what the harness could not see (a test it took for in flight that had finished), and
 *     a correction it made for a test whose start precedes the snapshot stands, since no record above the snapshot touches that test; the
 *     next launch writes the journal up with whatever the snapshot knows and the journal lacks.
 *  6. A record counts as present once it is read whole. A line that is torn or whose payload does not import changes nothing, the pass
 *     total included. A record of a type this reader does not know is present and contributes only the pass total it may carry.
 *  7. A journal fault ends journal mode for the pass. The first record the journal cannot take, or a journal that cannot be opened, makes
 *     the controller close the journal, render index.json at once and, for the rest of this launch, render it before every dispatch, as it
 *     did before the journal existed. Each render that succeeds sets aside whatever journal file is still at the path (a file held by
 *     another process is tried again at the next render), so readers find no journal and take the snapshot alone. Until a render succeeds
 *     the closed journal stays where it is as the newest record; every render of the pass is numbered past its last record, so a reader
 *     prefers the snapshot by rule 3 as soon as there is one. Nothing is retried, counted or rendered on a per-record basis beyond that
 *     one rule. A pass the controller runs without a journal by decision takes the same route from its start: a leftover at the path
 *     that could not be set aside (rule 1), a continued snapshot that could not take the new id, or a report path under the automation
 *     transient folder, which every worker's session reset deletes.
 *  8. The record precedes the request. The controller appends testStarted (or, running without a journal, renders index.json) before it
 *     asks a worker to run a test, so no reader finds a test as not run while a worker may be running it; a crash between record and
 *     request reads as a test that exited prematurely. The record also precedes the first snapshot, so that snapshot covers it. Without a
 *     journal, a render that fails lets the request go out unrecorded, as before the journal.
 */
class FAutomationPassJournal
{
public:
	static AUTOMATIONCONTROLLER_API const TCHAR* FileName;

	static AUTOMATIONCONTROLLER_API FString GetPath(const FString& ReportExportPath);

	AUTOMATIONCONTROLLER_API FAutomationPassJournal();
	AUTOMATIONCONTROLLER_API ~FAutomationPassJournal();

	/**
	 * Opens the journal for writing. The sequence continues from FirstSeq: the last record read when appending, the record the snapshot present
	 * at the start names otherwise. The file is replaced when not appending.
	 */
	AUTOMATIONCONTROLLER_API bool Open(const FString& ReportExportPath, bool bAppend, int32 FirstSeq = 0);
	AUTOMATIONCONTROLLER_API void Close();
	/**
	 * Closes the journal and takes its file off the path readers use (moved to .stale, or deleted), so no reader pairs it with the snapshots
	 * that carry the pass from here. Called after each successful render of a faulted pass until the file is gone: until a render has
	 * succeeded the file is the newest record and stays. A file that cannot be moved or deleted yet stays, outranked by snapshots numbered
	 * past its last record, and is tried again at the next render.
	 */
	AUTOMATIONCONTROLLER_API void Abandon();
	/**
	 * For a pass that will not open the journal at this path (a leftover that could not be set aside, a snapshot that could not take the
	 * new id, or a report path under the automation transient folder): records the path, so that Abandon can retry the set-aside at every
	 * render, and takes the sequence past the file's last record when there is a file and it can be read.
	 */
	AUTOMATIONCONTROLLER_API void NoteUnopenable(const FString& ReportExportPath, int32 FirstSeq);
	bool IsOpen() const { return File.IsValid(); }
	int32 GetLastSeq() const { return Seq; }

	AUTOMATIONCONTROLLER_API bool WriteHeader(const FAutomationPassJournalHeader& Header);
	AUTOMATIONCONTROLLER_API bool WriteDevice(const FAutomationDeviceInfo& Device);
	AUTOMATIONCONTROLLER_API bool WriteTestStarted(const FAutomationPassJournalTestStarted& Started);
	/** The current result of one test, complete; a reader replaces whatever it held for that test path. */
	/** PassDuration is the pass total as the controller holds it after this result; a fold takes the total from the last record that carries one. */
	/** ComparisonExportDirectory, when given, is the export this result completed: it travels on the same record, so no crash can part them. */
	AUTOMATIONCONTROLLER_API bool WriteTestResult(const FAutomatedTestResult& Result, float PassDuration, const FString* ComparisonExportDirectory = nullptr);
	/** The pass-level export on its own, for a resume that seeds a snapshot's export into a journal that lacks it. */
	AUTOMATIONCONTROLLER_API bool WriteComparisonExport(const FString& Directory);
	AUTOMATIONCONTROLLER_API bool WriteSnapshot(const FString& SnapshotFile);

	/**
	 * Folds a whole journal into pass results. Fails when the file is missing or holds no header; OutResults is untouched then.
	 * OutLastSeq is the highest sequence number read; OutDroppedLines counts lines that were torn or unparseable; OutMissingRecords counts
	 * numbers absent between the first header's number and OutLastSeq (a writer that could not append a record leaves its number unused).
	 */
	static AUTOMATIONCONTROLLER_API bool Load(const FString& ReportExportPath, FAutomatedTestPassResults& OutResults, int32& OutLastSeq, int32* OutDroppedLines = nullptr, int32* OutMissingRecords = nullptr);

	/**
	 * Applies the journal records numbered above AfterSeq onto InOutResults, a snapshot rendered at AfterSeq. A pass resumes from the newest
	 * snapshot plus the records that followed it: records the snapshot covers need not have reached the file, and records lost after it are
	 * counted in OutMissingRecords. Fails only when the journal cannot be read; InOutResults is untouched then.
	 */
	static AUTOMATIONCONTROLLER_API bool Replay(const FString& ReportExportPath, FAutomatedTestPassResults& InOutResults, int32 AfterSeq, int32& OutLastSeq, int32* OutDroppedLines = nullptr, int32* OutMissingRecords = nullptr);

	/** Builds the header for a pass about to run: every test in Results as planned, plus its devices, under the pass id Results carries. */
	static AUTOMATIONCONTROLLER_API FAutomationPassJournalHeader MakeHeader(const FAutomatedTestPassResults& Results, const FString& ReportExportPath);

	/**
	 * The pass id of the journal's first header record, empty for a journal written before ids; lines that do not parse before it are skipped.
	 * False when there is no journal, or when the first record that parses is not a header.
	 */
	static AUTOMATIONCONTROLLER_API bool ReadPassId(const FString& ReportExportPath, FString& OutPassId);

	/** The record the directory's index.json names (journalSeq); 0 when there is none or it cannot be read. */
	static AUTOMATIONCONTROLLER_API int32 ReadSnapshotSeq(const FString& ReportExportPath);

	/**
	 * Finishes a replacement of index.json that a crash cut between the delete and the rename: when index.json is absent and index.json.tmp is
	 * present, the latter is moved into place. True when index.json is present afterwards. Readers call it before reading the directory.
	 */
	static AUTOMATIONCONTROLLER_API bool FinishInterruptedSnapshot(const FString& ReportExportPath);

	/**
	 * Removes the pass state a directory holds, so a fresh pass cannot be paired with another pass's snapshot. The journal is set aside
	 * (.stale) rather than deleted, whatever the reason the pass start found it, since it may hold records no snapshot has; one that cannot
	 * be moved stays (the return value is false), and the caller, finding it still at the path, runs without a journal rather than open
	 * over it. index.json goes unless
	 * bKeepSnapshot: a pass that continues from a snapshot alone keeps it until its own first render replaces it. A leftover index.json.tmp
	 * goes in both cases, so no later reader finishes it into a pass it does not belong to.
	 */
	static AUTOMATIONCONTROLLER_API bool ClearPassState(const FString& ReportExportPath, bool bKeepSnapshot = false);

private:
	static bool Fold(const FString& ReportExportPath, FAutomatedTestPassResults& InOutResults, int32 AfterSeq, bool bRequireHeader, int32& OutLastSeq, int32* OutDroppedLines, int32* OutMissingRecords);
	/** Takes the journal file off its path: moved to .stale, or deleted; false when it stays. */
	bool SetAsideFile();

	bool WriteRecord(const TCHAR* Type, const TSharedRef<FJsonObject>& Payload, const double* PassDuration = nullptr, const FString* ComparisonExportDirectory = nullptr);

	template<typename StructType>
	bool WriteStructRecord(const TCHAR* Type, const StructType& Payload, const double* PassDuration = nullptr, const FString* ComparisonExportDirectory = nullptr);

	TUniquePtr<IFileHandle> File;
	FString Path;
	int32 Seq = 0;
	/** The file ends in a torn line; the next record must start a new one. */
	bool bNeedsNewline = false;
	bool bWriteFailureLogged = false;
	bool bSetAsideFailureLogged = false;
};
