// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Mutex.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Misc/Optional.h"
#include "Misc/OutputDeviceFile.h"
#include "OpenTelemetry/OTelJsonUtils.h"
#include "Templates/UniquePtr.h"
#include "VerseTelemetrySink.h"
#include "VerseTelemetryFileSink.generated.h"

#define UE_API VERSETELEMETRY_API

// Filename is the absolute path of the closed file. SessionId is the ID passed to BeginSession, which is empty for the first session.
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnVerseTelemetryFileClosed, const FString& /*Filename*/, const FString& /*SessionId*/);

/**
 * Writes each record to a file as one line of OTLP/JSON (JSON Lines), with no header or byte order mark.
 * Each session's series are tracked from the time the session began, see UE::OpenTelemetry::FOtlpSessionSerializer.
 * The file is opened when the first record of a session arrives, so no file is created if nothing is recorded.
 * EndSession closes the file so that it can be moved or uploaded, and the first record after BeginSession opens a new one.
 * Each session after the first writes to its own file, named after the ID passed to BeginSession or, if there is none, the UTC time the
 * session began, eg FortniteGame-Telemetry-<SessionId>.jsonl. This lets a finished session's file be uploaded while the next one records.
 * The sink never reopens a file it has written, so a session whose name matches an earlier one's, eg from a repeated session ID or IDs
 * that only differ in characters that aren't valid in a filename, writes to an indexed file such as FortniteGame-Telemetry-<SessionId>_2.jsonl,
 * as it does when another process has the file open. An existing file at the path is backed up first, as with the log file.
 * OnFileClosed reports each file once it is closed, so a caller can move or upload it without guessing which session produced output.
 * The -VerseTelemetryFile command line switch enables this sink, and -VerseTelemetryFile=<path> overrides Filename.
 */
UCLASS(MinimalAPI, Config = Engine)
class UVerseTelemetryFileSink : public UVerseTelemetrySink
{
	GENERATED_BODY()

public:

	// The log file's path with "-Telemetry.jsonl" in place of its extension, eg Saved/Logs/FortniteGame-Telemetry.jsonl
	[[nodiscard]] UE_API static FString GetDefaultFilename();

	//~ Begin UVerseTelemetrySink
	UE_API virtual void Initialize() override;
	UE_API virtual void Deinitialize() override;
	UE_API virtual void RecordTelemetry(const FVerseTelemetryRecord& Record) override;
	UE_API virtual void Flush() override;
	UE_API virtual void BeginSession(FStringView InSessionId) override;
	UE_API virtual void EndSession() override;
	//~ End UVerseTelemetrySink

	/**
	 * Path of the file being written. This differs from the requested path if another process had that file open, or this sink wrote it before.
	 * After EndSession, this is the file the session was written to until the next session opens a file.
	 */
	UE_API FString GetFilename() const;

	/**
	 * Broadcast when a session's file is closed by EndSession, BeginSession or Deinitialize, after which the file is complete.
	 * Not broadcast for a session that recorded nothing, as no file is created.
	 * Called on the thread that ended the session, without the sink's lock held, so handlers may call back into the sink.
	 */
	FOnVerseTelemetryFileClosed& OnFileClosed() { return FileClosedDelegate; }

	// Path of the file to write. A relative path is relative to the project log directory. If blank, GetDefaultFilename() is used.
	UPROPERTY(Config)
	FString Filename;

	/**
	 * Most bytes a session's file may hold. A record that would take the file past this is discarded, as is every later record in the
	 * session, and a warning is logged. 0 means no limit. Bounds the disk space a session can use, whatever is being recorded.
	 */
	UPROPERTY(Config)
	int64 MaxBytesPerSession = 0;

private:

	struct FClosedFile
	{
		FString Filename;
		FString SessionId;
	};

	// Must be called with Mutex held. ResolvedFilename with a suffix from the session ID, or from the time if the ID is empty.
	FString MakeSessionFilename(FStringView InSessionId) const;

	// Must be called with Mutex held
	bool OpenFile();

	// Must be called with Mutex held. Returns the file that was closed, or nothing if no file was open.
	TOptional<FClosedFile> CloseFile();

	// Must be called without Mutex held
	void BroadcastFileClosed(const TOptional<FClosedFile>& ClosedFile);

	FOnVerseTelemetryFileClosed FileClosedDelegate;

	mutable UE::FMutex Mutex;

	// ID passed to BeginSession for the current session
	FString SessionId;

	// Bytes written to the current session's file
	int64 SessionBytesWritten = 0;

	// Absolute path resolved from Filename when the sink is initialized. The first session writes here, and later sessions add a suffix.
	FString ResolvedFilename;

	// Every file the sink has opened, kept across sessions and Initialize, so it never reopens and overwrites one of them
	TSet<FString> OpenedFilenames;

	// Absolute path the current session tries to write to first
	FString SessionFilename;

	// Absolute path of the file being written
	FString OutputFilename;

	UE::OpenTelemetry::FOtlpSessionSerializer Serializer;

	// AsyncWriter writes to FileArchive, so must be destroyed first
	TUniquePtr<FArchive> FileArchive;
	TUniquePtr<FAsyncWriter> AsyncWriter;
	
	// Set to false when BeginSession is called, set in EndSession.
	bool bSessionEnded = false;

	// Set when the file could not be opened, the session reached MaxBytesPerSession or the session has ended, after which records are
	// discarded until the next session begins
	bool bStopped = false;

	// Set by EndSession until the next session begins, so that the first record discarded after it logs a warning. The other reasons for
	// stopping log when they happen, but a record that arrives after its session ended would otherwise vanish without a trace.
	bool bWarnOfRecordAfterEnd = false;
};

#undef UE_API
