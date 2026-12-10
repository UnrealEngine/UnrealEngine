// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "CompilerContext.h"

namespace ASDTool
{
struct FSODBEntry;

// Keys are the complete opaque FSODBEntry::Key bytes, encoded as canonical uppercase hex.
// They are deliberately not hashes of keys or positions in a particular SQLite enumeration.
FString GroupKeyToString(TConstArrayView<uint8> Key);

struct FCompileRequest
{
	FString RequestId;
	FString BatchId;
	TArray<FString> GroupKeys;
};

bool SerializeCompileRequest(const FCompileRequest& Request, TArray<uint8>& OutUtf8, FString& OutError);
bool ParseCompileRequest(const FString& Json, FCompileRequest& OutRequest, FString& OutError);
// nullptr selects every entry. A present request with an empty GroupKeys array selects nothing.
bool ResolveCompileSelection(const TArray<FSODBEntry>& Entries, const FCompileRequest* Request,
	TArray<int32>& OutIndices, FString& OutError);

struct FCompileOutcomeRecord
{
	FString GroupKey;
	int32 HResult = 0;
	ECompileOutcome Outcome = ECompileOutcome::CompilerFailure;
};

// Transport-independent compile data, not scheduling state. Outcomes contain failed and
// unsupported entries only; successes are counted. Infrastructure failures are separate and
// must never be added to per-PSO failure counts a second time.
struct FCompileReport
{
	FString RequestId;
	FString BatchId;
	int32 NumRequested = 0;
	int32 NumSucceeded = 0;
	int32 NumFailed = 0;
	int32 NumSkippedUnsupported = 0;
	bool bFatal = false;
	FString FatalStage;
	FString Error;
	TArray<FCompileOutcomeRecord> Outcomes;

	void AddOutcome(TConstArrayView<uint8> Key, int32 Hr, ECompileOutcome Outcome);

	// The compiler can report success for a key without storing object code for it (seen with
	// AMD preview drivers on partial programs). Records such keys as deterministic compiler
	// failures, so the rest of the job still publishes, and names them in a warning. Callers
	// that already counted these keys as succeeded must take them back out of NumSucceeded.
	void AddMissingObjectCode(TConstArrayView<FString> MissingKeys, const TCHAR* BackendLabel,
		const FString& AdapterFamily, uint64 ABI);
};

bool WriteCompileReport(const FString& Path, const FCompileReport& Report);
bool ParseCompileReport(TConstArrayView<uint8> Utf8, FCompileReport& OutReport, FString& OutError);
bool ReadCompileReport(const FString& Path, FCompileReport& OutReport, FString& OutError);
// Validate data even for a fatal worker so genuine per-PSO diagnostics can be preserved.
bool ValidateCompileReportData(const FCompileReport& Report, const FString& ExpectedRequestId,
	const FString& ExpectedBatchId, TConstArrayView<FString> ExpectedKeys, FString& OutError);
bool ValidateCompileReport(const FCompileReport& Report, const FString& ExpectedRequestId,
	const FString& ExpectedBatchId, TConstArrayView<FString> ExpectedKeys, FString& OutError);
} // namespace ASDTool
