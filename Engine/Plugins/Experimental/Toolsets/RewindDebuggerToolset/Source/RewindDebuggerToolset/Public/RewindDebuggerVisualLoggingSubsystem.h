// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Misc/Guid.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "ToolsetRegistry/ToolsetPermissionProvider.h"
#include "VisualLogger/VisualLoggerScriptingTypes.h"

#include "RewindDebuggerVisualLoggingSubsystem.generated.h"

class FSubsystemCollectionBase;

/** The Rewind Debugger's analysis session, as ListSessions reports it. */
USTRUCT()
struct FRewindDebuggerVisualLogSession
{
	GENERATED_BODY()

	/**
	 * Names this session for the reads.
	 * A new recording or an opened trace is a new session with a new id.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	FGuid SessionId;

	/** The analysis session's name; not unique over time. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Name;

	/** Opened from a trace file rather than a recording or a live connection. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsTraceFile = false;

	/** The Rewind Debugger is recording. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsRecording = false;

	/** Analysis has processed all of the trace; until then the reads return what is analyzed so far. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsAnalysisComplete = false;
};

/** An object that logged Visual Logger entries into the session. */
USTRUCT()
struct FRewindDebuggerVisualLogObject
{
	GENERATED_BODY()

	/** The trace's object id, as RewindDebuggerToolset reports it. */
	UPROPERTY(meta = (PythonReadOnly))
	int64 ObjectId = 0;

	UPROPERTY(meta = (PythonReadOnly))
	FString Name;

	UPROPERTY(meta = (PythonReadOnly))
	FString ClassName;

	UPROPERTY(meta = (PythonReadOnly))
	int32 NumEntries = 0;

	/** Entry.TimeStamp of the object's first entry in trace order, in recording time. */
	UPROPERTY(meta = (PythonReadOnly))
	double FirstTime = 0.0;

	/** Entry.TimeStamp of the object's last entry in trace order, in recording time. */
	UPROPERTY(meta = (PythonReadOnly))
	double LastTime = 0.0;
};

/** One Visual Logger entry of the session. */
USTRUCT()
struct FRewindDebuggerVisualLogEntry
{
	GENERATED_BODY()

	/** Profiler time the trace keyed the entry by, the time base of RewindDebuggerToolset's trace event reads. */
	UPROPERTY(meta = (PythonReadOnly))
	double TraceTime = 0.0;

	/**
	 * Entry.TimeStamp is recording time: the owner world's elapsed time since the recording started, the Rewind Debugger timeline's axis.
	 * It is per owner world and holds still while that world is paused.
	 * Entry.WorldTimeStamp is the owner world's time when the entry was made.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	FVisualLoggerEntryInfo Entry;
};

/** Result of GetVisualLogEntries. */
USTRUCT()
struct FRewindDebuggerVisualLogEntriesResult
{
	GENERATED_BODY()

	/** In trace order. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FRewindDebuggerVisualLogEntry> Entries;

	/**
	 * More entries matched than the result holds (10000).
	 * Call again with the skip count advanced by Entries.Num().
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bTruncated = false;
};

/**
 * Script access to the Visual Logger entries recorded into the Rewind Debugger's analysis session.
 * Open or record the session with RewindDebuggerToolset (open_trace, start_recording), then take its id from ListSessions.
 * A read with the id of a session the debugger has since replaced raises; call ListSessions again for the new one.
 * Only objects the trace recorded as objects are listed: their entries need the Object channel next to the VisualLogger channel.
 * Every failure raises a script error.
 */
UCLASS(MinimalAPI)
class URewindDebuggerVisualLoggingSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:
	REWINDDEBUGGERTOOLSET_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	REWINDDEBUGGERTOOLSET_API virtual void Deinitialize() override;

	/** Register or unregister the toolset at runtime. */
	void SetToolsetEnabled(bool bEnabled);

	/**
	 * The Rewind Debugger's analysis session: empty before a recording or a trace was opened, otherwise one entry.
	 * The id stays the same as long as the debugger keeps the session.
	 */
	UFUNCTION(Category = "RewindDebugger|VisualLogging", meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	static REWINDDEBUGGERTOOLSET_API TArray<FRewindDebuggerVisualLogSession> ListSessions();

	/**
	 * The objects with Visual Logger entries in the session.
	 * @param SessionId From ListSessions.
	 */
	UFUNCTION(Category = "RewindDebugger|VisualLogging", meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	static REWINDDEBUGGERTOOLSET_API TArray<FRewindDebuggerVisualLogObject> GetVisualLogObjects(const FGuid& SessionId);

	/**
	 * The object's entries whose Entry.TimeStamp is in [StartTime, EndTime], both in recording time, finite, StartTime not after EndTime.
	 * An object of the trace without Visual Logger entries returns none.
	 * @param SessionId From ListSessions.
	 * @param ObjectId From GetVisualLogObjects or RewindDebuggerToolset's list_objects.
	 * @param SkipCount Matching entries to skip before the first one returned; not negative.
	 */
	UFUNCTION(Category = "RewindDebugger|VisualLogging", meta = (AICallable, PythonCallable, AIAccessMode = "Read"))
	static REWINDDEBUGGERTOOLSET_API FRewindDebuggerVisualLogEntriesResult GetVisualLogEntries(
		const FGuid& SessionId, int64 ObjectId, double StartTime, double EndTime, int32 SkipCount = 0);

	//~ Begin IToolsetProvider Interface
	virtual bool IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End IToolsetProvider Interface

private:
	bool bToolsetRegistered = false;
};
