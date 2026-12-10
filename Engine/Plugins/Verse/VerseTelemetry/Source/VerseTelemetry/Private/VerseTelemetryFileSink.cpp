// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTelemetryFileSink.h"
#include "Async/UniqueLock.h"
#include "Containers/Utf8String.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformOutputDevices.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "OpenTelemetry/OTelJsonUtils.h"
#include "OpenTelemetry/OTelTimeUtils.h"
#include "VerseTelemetryLogging.h"
#include "VerseTelemetryRecord.h"

namespace UE::VerseTelemetry::Private
{
	// Matches the number of attempts FOutputDeviceFile makes to find an unused log filename
	constexpr int32 MaxFileAttempts = 32;

	static TUniquePtr<FArchive> CreateFileWriter(const FString& InFilename)
	{
#if !UE_BUILD_SHIPPING || PRESERVE_LOG_BACKUPS_IN_SHIPPING
		FOutputDeviceFile::CreateBackupCopy(*InFilename);
#endif

		return TUniquePtr<FArchive>(IFileManager::Get().CreateFileWriter(*InFilename, FILEWRITE_AllowRead));
	}
}

FString UVerseTelemetryFileSink::GetDefaultFilename()
{
	return FPaths::GetBaseFilename(FPlatformOutputDevices::GetAbsoluteLogFilename(), false) + TEXT("-Telemetry.jsonl");
}

void UVerseTelemetryFileSink::Initialize()
{
	FString RequestedFilename;
	if (!FParse::Value(FCommandLine::Get(), TEXT("VerseTelemetryFile="), RequestedFilename))
	{
		RequestedFilename = Filename;
	}

	if (RequestedFilename.IsEmpty())
	{
		RequestedFilename = GetDefaultFilename();
	}

	UE::TUniqueLock Lock(Mutex);
	ResolvedFilename = FPaths::ConvertRelativePathToFull(FPaths::ConvertRelativePathToFull(FPaths::ProjectLogDir()), RequestedFilename);
	SessionFilename = ResolvedFilename;
	OutputFilename = ResolvedFilename;
	SessionId.Reset();
	SessionBytesWritten = 0;
	Serializer.BeginSession(UE::OpenTelemetry::DateTimeNowToUnixNano());
	bStopped = false;
	bWarnOfRecordAfterEnd = false;
	bSessionEnded = false;
}

void UVerseTelemetryFileSink::Deinitialize()
{
	EndSession();
}

void UVerseTelemetryFileSink::RecordTelemetry(const FVerseTelemetryRecord& Record)
{
	UE::TUniqueLock Lock(Mutex);

	if (bStopped)
	{
		if (bWarnOfRecordAfterEnd)
		{
			UE_LOGF(LogVerseTelemetry, Warning,
				"%ls was recorded after its telemetry session ended, so it was discarded, as are any later records until the next session begins.",
				*Record.InstrumentName);
			bWarnOfRecordAfterEnd = false;
		}
		return;
	}

	FUtf8String Line = Serializer.ToOtlpJson(Record);
	if (Line.IsEmpty())
	{
		return;
	}
	Line.AppendChar(UTF8TEXT('\n'));

	if (MaxBytesPerSession > 0 && SessionBytesWritten + Line.Len() > MaxBytesPerSession)
	{
		UE_LOGF(LogVerseTelemetry, Warning,
			"Verse telemetry for %ls reached the limit of %lld bytes per session, so the rest of the session's records will be discarded.",
			*SessionFilename, MaxBytesPerSession);
		bStopped = true;
		return;
	}

	if (!AsyncWriter && !OpenFile())
	{
		bStopped = true;
		return;
	}

	AsyncWriter->Serialize(Line.GetCharArray().GetData(), Line.Len());
	SessionBytesWritten += Line.Len();
}

void UVerseTelemetryFileSink::Flush()
{
	UE::TUniqueLock Lock(Mutex);

	if (AsyncWriter)
	{
		AsyncWriter->Flush();
	}
}

void UVerseTelemetryFileSink::BeginSession(FStringView InSessionId)
{
	TOptional<FClosedFile> ClosedFile;
	{
		UE::TUniqueLock Lock(Mutex);
		ClosedFile = CloseFile();
		SessionId = InSessionId;
		SessionFilename = MakeSessionFilename(InSessionId);
		SessionBytesWritten = 0;
		Serializer.BeginSession(UE::OpenTelemetry::DateTimeNowToUnixNano());
		bStopped = false;
		bWarnOfRecordAfterEnd = false;
		bSessionEnded = false;
	}

	BroadcastFileClosed(ClosedFile);
}

void UVerseTelemetryFileSink::EndSession()
{
	TOptional<FClosedFile> ClosedFile;
	{
		UE::TUniqueLock Lock(Mutex);

		if (bSessionEnded)
		{
			UE_LOGF(LogVerseTelemetry, Verbose, "Repeat call to EndSession. Ignoring.");
			return;
		}
		
		bStopped = true;
		bWarnOfRecordAfterEnd = true;
		bSessionEnded = true;
		ClosedFile = CloseFile();
	}

	BroadcastFileClosed(ClosedFile);
}

FString UVerseTelemetryFileSink::GetFilename() const
{
	UE::TUniqueLock Lock(Mutex);
	return OutputFilename;
}

FString UVerseTelemetryFileSink::MakeSessionFilename(FStringView InSessionId) const
{
	// Falling back to the time means a session never reuses the file of an earlier one, which may still be being uploaded
	const FString SessionSuffix = InSessionId.IsEmpty()
		? FDateTime::UtcNow().ToString(TEXT("%Y.%m.%d-%H.%M.%S.%s"))
		: FPaths::MakeValidFileName(FString(InSessionId), TEXT('_'));

	return FString::Printf(TEXT("%s-%s%s"),
		*FPaths::GetBaseFilename(ResolvedFilename, false), *SessionSuffix, *FPaths::GetExtension(ResolvedFilename, true));
}

bool UVerseTelemetryFileSink::OpenFile()
{
	using namespace UE::VerseTelemetry::Private;

	OutputFilename = SessionFilename;
	const FString FilenameWithoutExtension = FPaths::GetBaseFilename(SessionFilename, false);
	const FString Extension = FPaths::GetExtension(SessionFilename, true);

	// An indexed filename is tried instead when another process, such as a server and client launched from the same project, is
	// writing to the file, or this sink has written it before. Reopening a file would overwrite one that may still be waiting to be
	// uploaded, eg when two session IDs only differ in characters that aren't valid in a filename.
	for (int32 FileIndex = 1; !FileArchive && FileIndex <= MaxFileAttempts; ++FileIndex)
	{
		FString CandidateFilename = FileIndex == 1
			? SessionFilename
			: FString::Printf(TEXT("%s_%d%s"), *FilenameWithoutExtension, FileIndex, *Extension);
		if (OpenedFilenames.Contains(CandidateFilename))
		{
			continue;
		}

		FileArchive = CreateFileWriter(CandidateFilename);
		if (FileArchive)
		{
			OutputFilename = MoveTemp(CandidateFilename);
		}
	}

	if (!FileArchive)
	{
		UE_LOGF(LogVerseTelemetry, Error, "Unable to open Verse telemetry file %ls. Telemetry will not be written to file.", *OutputFilename);
		return false;
	}

	OpenedFilenames.Add(OutputFilename);
	AsyncWriter = MakeUnique<FAsyncWriter>(*FileArchive);
	UE_LOGF(LogVerseTelemetry, Log, "Writing Verse telemetry to %ls", *OutputFilename);
	return true;
}

TOptional<UVerseTelemetryFileSink::FClosedFile> UVerseTelemetryFileSink::CloseFile()
{
	if (!AsyncWriter)
	{
		return {};
	}

	// Destroying the writer flushes it to the archive
	AsyncWriter.Reset();
	FileArchive.Reset();
	return FClosedFile{ OutputFilename, SessionId };
}

void UVerseTelemetryFileSink::BroadcastFileClosed(const TOptional<FClosedFile>& ClosedFile)
{
	if (ClosedFile.IsSet())
	{
		FileClosedDelegate.Broadcast(ClosedFile->Filename, ClosedFile->SessionId);
	}
}
