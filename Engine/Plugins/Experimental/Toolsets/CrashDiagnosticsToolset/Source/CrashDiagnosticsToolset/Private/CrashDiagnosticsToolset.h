// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Columns/TedsCrashColumns.h"
#include "Misc/Optional.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "CrashDiagnosticsToolset.generated.h"

/** Summary of a single Unreal Editor crash. */
USTRUCT()
struct FEditorCrashSummary
{
	GENERATED_BODY()

	/** Unique identifier for this crash. */
	UPROPERTY()
	FString CrashGUID;

	/** Time of the crash as "<local> (UTC: <utc>)". The local half uses the editor's timezone, not the crash origin's. */
	UPROPERTY()
	FString TimeOfCrash;

	/** The error message of the crash. */
	UPROPERTY()
	FString ErrorMessage;

	/** The type of crash. */
	UPROPERTY()
	FString CrashType;
};

/** Full details of a single Unreal Editor crash. */
USTRUCT()
struct FEditorCrashDetails : public FEditorCrashSummary
{
	GENERATED_BODY()

	FEditorCrashDetails() = default;
	explicit FEditorCrashDetails(const FEditorCrashSummary& InSummary)
		: FEditorCrashSummary(InSummary)
	{
	}
	explicit FEditorCrashDetails(FEditorCrashSummary&& InSummary)
		: FEditorCrashSummary(MoveTemp(InSummary))
	{
	}

	/** Engine version of the crashed editor, with its changelist and branch. Can be empty. */
	UPROPERTY()
	FString EngineVersion;

	/** The call stack at the time of the crash. */
	UPROPERTY()
	FString CallStack;

	/** Hint over what the user was doing at the time of the crash. Can be empty. */
	UPROPERTY()
	FString UserActivityHint;

	/** Part of the code that triggered the crash. Can be empty. */
	UPROPERTY()
	FString SourceContext;

	/** Path to the crash log file on disk. Pass it as LogFilePath to the Logs toolset's GetLogEntries to read the log. Can be empty. */
	UPROPERTY()
	FString CrashLogPath;

	/** Known issues of this crash found by the registered providers. Empty when none is known yet. */
	UPROPERTY()
	TArray<FEditorCrashKnownIssue> KnownIssues;
};


/**
 * Provides tools for querying and explaining previous Unreal Editor crashes.
 */
UCLASS()
class UCrashDiagnosticsToolset : public UToolsetDefinition
{
	GENERATED_BODY()
public:

	/**
	 * Returns summaries of recent Unreal Editor crashes from previous sessions, sorted most-recent-first.
	 * Does not include ensures - crashes only.
	 * @param NumberToRetrieve Maximum number of summaries to return. Pass 0 or a negative value for no limit.
	 * @return The crash summaries, most recent first.
	 */
	UFUNCTION(meta = (AICallable), Category = "Crash Diagnostics")
	static TArray<FEditorCrashSummary> GetRecentCrashes(int32 NumberToRetrieve = 10);

	/**
	 * Returns the full details of a specific crash by its GUID.
	 * Use this after obtaining a summary from GetRecentCrashes.
	 * Report EngineVersion as the engine version of the crashed editor, not the engine version of the running editor.
	 * In an optimized build, the linker can merge identical functions, so a template frame in CallStack, such as a delegate, can show an unrelated class name.
	 * @param CrashGUID The crash GUID to look up.
	 * @return The crash details, or an unset optional if no crash matches the GUID.
	 */
	UFUNCTION(meta = (AICallable), Category = "Crash Diagnostics")
	static TOptional<FEditorCrashDetails> GetCrashDetails(const FString& CrashGUID);
};
