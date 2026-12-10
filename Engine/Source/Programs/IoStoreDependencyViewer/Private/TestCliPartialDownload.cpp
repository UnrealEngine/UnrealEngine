// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IoStoreDependencyViewer.h"

// For UnreadableTocVersionReason: the partial-load assertion below matches the loader's own
// reason strings, so it takes the phrase from the loader rather than repeating it.
#include "IoStoreLoader.h"

// PlatformFileManager.h only forward-declares IPlatformFile; the definition this file needs for
// FileExists/DeleteFile/FileSize is in GenericPlatformFile.h.
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogPartialDownloadTest, Log, All);

namespace
{
	constexpr double DefaultChildTimeoutSeconds = 3600.0;

	/**
	 * Runs a child process, streaming its stdout so a stall still leaves the output collected so far.
	 * ExecProcess is unbounded, and the cloud fetches this test drives are exactly what stalls, so a
	 * regression test built on it could hang indefinitely with nothing to show.
	 *
	 * @return false if the child could not be launched or exceeded TimeoutSeconds
	 */
	bool RunChildWithTimeout(
		const FString& ExePath,
		const FString& Params,
		double TimeoutSeconds,
		int32& OutReturnCode,
		FString& OutStdOut)
	{
		void* ReadPipe = nullptr;
		void* WritePipe = nullptr;
		if (!FPlatformProcess::CreatePipe(ReadPipe, WritePipe))
		{
			UE_LOGF(LogPartialDownloadTest, Error, "Failed to create pipe for child process");
			return false;
		}

		FProcHandle Proc = FPlatformProcess::CreateProc(
			*ExePath, *Params, /*bLaunchDetached*/ false, /*bLaunchHidden*/ true,
			/*bLaunchReallyHidden*/ true, nullptr, 0, nullptr, WritePipe);

		if (!Proc.IsValid())
		{
			FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
			UE_LOGF(LogPartialDownloadTest, Error, "Failed to launch %ls", *ExePath);
			return false;
		}

		const double StartTime = FPlatformTime::Seconds();
		bool bTimedOut = false;

		while (FPlatformProcess::IsProcRunning(Proc))
		{
			OutStdOut += FPlatformProcess::ReadPipe(ReadPipe);

			if (FPlatformTime::Seconds() - StartTime > TimeoutSeconds)
			{
				bTimedOut = true;
				UE_LOGF(LogPartialDownloadTest, Error,
					"Child exceeded %.0fs timeout - terminating", TimeoutSeconds);
				FPlatformProcess::TerminateProc(Proc, /*KillTree*/ true);
				break;
			}

			FPlatformProcess::Sleep(0.1f);
		}

		// Drain whatever the child wrote between the last read and exiting.
		OutStdOut += FPlatformProcess::ReadPipe(ReadPipe);

		OutReturnCode = -1;
		FPlatformProcess::GetProcReturnCode(Proc, &OutReturnCode);
		FPlatformProcess::CloseProc(Proc);
		FPlatformProcess::ClosePipe(ReadPipe, WritePipe);

		return !bTimedOut;
	}

	// Pulls the count out of "Loaded <N> total assets/chunks". Returns INDEX_NONE if absent, which is
	// itself a failure - the CLI prints it on every successful load.
	int64 ParseLoadedAssetCount(const FString& Output)
	{
		const TCHAR* Marker = TEXT("Loaded ");
		const TCHAR* Suffix = TEXT(" total assets/chunks");

		const int32 SuffixPos = Output.Find(Suffix, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
		if (SuffixPos == INDEX_NONE)
		{
			return INDEX_NONE;
		}

		const int32 MarkerPos = Output.Find(Marker, ESearchCase::CaseSensitive, ESearchDir::FromEnd, SuffixPos);
		if (MarkerPos == INDEX_NONE)
		{
			return INDEX_NONE;
		}

		const int32 NumberStart = MarkerPos + FCString::Strlen(Marker);
		return FCString::Atoi64(*Output.Mid(NumberStart, SuffixPos - NumberStart));
	}

	/**
	 * Collects the child's "PARTIAL LOAD: ..." line and the grouped "<N> container(s): <reason>"
	 * lines that follow it, so this test's own log carries the counts and reasons -- nothing else
	 * echoes the child's stdout.
	 *
	 * Read from stdout rather than from the export's containerLoad object on purpose. The export
	 * for a real build is gigabytes, and loading it to an FString and through a JSON DOM to reach
	 * one small object would cost many times that in memory. The sibling parsers in this file
	 * read the child's log for the same reason.
	 *
	 * Does not stop at the first non-matching line: the child's container tasks share one pipe,
	 * so an unrelated log line can land between the summary and its reasons.
	 */
	void ExtractPartialLoadReport(const FString& Output, TArray<FString>& OutLines)
	{
		TArray<FString> AllLines;
		Output.ParseIntoArrayLines(AllLines, /*bCullEmpty*/ true);

		bool bInReport = false;
		for (const FString& Line : AllLines)
		{
			if (Line.Contains(TEXT("PARTIAL LOAD:"), ESearchCase::CaseSensitive))
			{
				bInReport = true;
				OutLines.Add(Line.TrimStartAndEnd());
			}
			else if (bInReport && Line.Contains(TEXT("container(s): "), ESearchCase::CaseSensitive))
			{
				OutLines.Add(Line.TrimStartAndEnd());
			}
		}
	}

	// Pulls both counts out of "Resolved <N> out of <M> dependency names". Both are needed: a run that
	// resolves none of a large total is a failure that a presence check on the line would miss.
	bool ParseResolvedDependencyCounts(const FString& Output, int64& OutResolved, int64& OutTotal)
	{
		const TCHAR* Marker = TEXT("Resolved ");
		const TCHAR* Middle = TEXT(" out of ");
		const TCHAR* Suffix = TEXT(" dependency names");

		const int32 SuffixPos = Output.Find(Suffix, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
		if (SuffixPos == INDEX_NONE)
		{
			return false;
		}

		const int32 MarkerPos = Output.Find(Marker, ESearchCase::CaseSensitive, ESearchDir::FromEnd, SuffixPos);
		if (MarkerPos == INDEX_NONE)
		{
			return false;
		}

		const int32 MiddlePos = Output.Find(Middle, ESearchCase::CaseSensitive, ESearchDir::FromStart, MarkerPos);
		if (MiddlePos == INDEX_NONE || MiddlePos > SuffixPos)
		{
			return false;
		}

		const int32 ResolvedStart = MarkerPos + FCString::Strlen(Marker);
		const int32 TotalStart = MiddlePos + FCString::Strlen(Middle);

		OutResolved = FCString::Atoi64(*Output.Mid(ResolvedStart, MiddlePos - ResolvedStart));
		OutTotal = FCString::Atoi64(*Output.Mid(TotalStart, SuffixPos - TotalStart));
		return true;
	}
}

/**
 * Partial download regression test.
 *
 * Runs this executable's own -ExportDeps -partial CLI as a child process and checks what it
 * produced. Going through the CLI rather than calling the loader directly means the test exercises
 * the argument handling, the zen partial download and the container load exactly as a user does,
 * and cannot drift from them.
 *
 * Requires -namespace= -bucket= -build-id= -DownloadPath=. Optional -timeout=<seconds> and
 * -keep-output (the export is otherwise deleted on success, since a full build writes gigabytes;
 * a failing run always keeps it for diagnosis).
 */
bool RunTestPartialDownload()
{
	UE_LOGF(LogPartialDownloadTest, Display, "========================================");
	UE_LOGF(LogPartialDownloadTest, Display, "Partial Download Test (drives the CLI)");
	UE_LOGF(LogPartialDownloadTest, Display, "========================================");

	FString Namespace, Bucket, BuildId, DownloadPath;
	if (!FParse::Value(FCommandLine::Get(), TEXT("namespace="), Namespace) ||
		!FParse::Value(FCommandLine::Get(), TEXT("bucket="), Bucket) ||
		!FParse::Value(FCommandLine::Get(), TEXT("build-id="), BuildId) ||
		!FParse::Value(FCommandLine::Get(), TEXT("DownloadPath="), DownloadPath))
	{
		UE_LOGF(LogPartialDownloadTest, Error,
			"Requires -namespace= -bucket= -build-id= -DownloadPath=");
		return false;
	}

	double TimeoutSeconds = DefaultChildTimeoutSeconds;
	FParse::Value(FCommandLine::Get(), TEXT("timeout="), TimeoutSeconds);

	const FString OutputPath = FPaths::Combine(DownloadPath, TEXT("cli-partial-deps.json"));
	const FString ExePath = FPlatformProcess::ExecutablePath();

	// -stdout so the child's log comes back through the pipe rather than only its log file.
	const FString Params = FString::Printf(
		// -AllowPartialLoad: this test's subject is on-demand chunk fetching, which the
		// .uondemandtoc side provides. Resident containers this binary cannot read (a newer
		// TOC version, say) must not fail the run, but the partial state is reported below
		// rather than ignored.
		TEXT("-ExportDeps -partial -AllowPartialLoad -namespace=\"%s\" -bucket=\"%s\" -BuildId=\"%s\" -DownloadPath=\"%s\" -output=\"%s\" -stdout -unattended -nopause"),
		*Namespace, *Bucket, *BuildId, *DownloadPath, *OutputPath);

	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();

	// A failing run deliberately keeps its export, and the name is fixed, so without this a later run
	// whose CLI dies before writing anything would still measure a non-zero size and pass the export
	// check against an artifact it never produced.
	if (PlatformFile.FileExists(*OutputPath) && !PlatformFile.DeleteFile(*OutputPath))
	{
		UE_LOGF(LogPartialDownloadTest, Error,
			"=== TEST FAILED === Could not remove stale export at %ls", *OutputPath);
		return false;
	}

	UE_LOGF(LogPartialDownloadTest, Display, "Running: %ls %ls", *ExePath, *Params);

	int32 ReturnCode = -1;
	FString StdOut;
	const bool bChildCompleted = RunChildWithTimeout(ExePath, Params, TimeoutSeconds, ReturnCode, StdOut);

	const int64 OutputSize = PlatformFile.FileSize(*OutputPath);
	const int64 LoadedAssets = ParseLoadedAssetCount(StdOut);

	int64 ResolvedDeps = 0;
	int64 TotalDeps = 0;
	const bool bFoundResolvedLine = ParseResolvedDependencyCounts(StdOut, ResolvedDeps, TotalDeps);

	UE_LOGF(LogPartialDownloadTest, Display, "  CLI exit code:   %d", ReturnCode);
	UE_LOGF(LogPartialDownloadTest, Display, "  Assets loaded:   %lld", LoadedAssets);
	UE_LOGF(LogPartialDownloadTest, Display, "  Deps resolved:   %lld of %lld", ResolvedDeps, TotalDeps);
	UE_LOGF(LogPartialDownloadTest, Display, "  Export size:     %lld bytes", OutputSize);

	bool bPassed = true;
	if (!bChildCompleted)
	{
		UE_LOGF(LogPartialDownloadTest, Error, "CLI did not complete");
		bPassed = false;
	}
	if (ReturnCode != 0)
	{
		UE_LOGF(LogPartialDownloadTest, Error, "CLI returned %d", ReturnCode);
		bPassed = false;
	}

	// -AllowPartialLoad makes the child exit 0 on any container failure, so ReturnCode no longer
	// says whether the run covered the build; the CLI's PARTIAL LOAD report is what does. Without
	// this a run reading a fraction of the containers would look identical to one reading all of
	// them, the exact confusion that made a 90-of-90 rejection read as success.
	//
	// The flag is a blanket; this test's tolerance is not, and it is an allow-list rather than a
	// deny-list. The ONLY excusable failure is a container whose TOC version this binary cannot
	// read -- that says nothing about the build or the fetch path. Everything else is a fetch or
	// I/O failure, which in -partial mode is exactly what this test covers: resident .utoc
	// containers pull their header chunks through Zen too, so "header could not be read after all
	// retries" is a fetch failure even though it names no on-demand TOC.
	{
		TArray<FString> PartialLoadLines;
		ExtractPartialLoadReport(StdOut, PartialLoadLines);
		if (PartialLoadLines.Num() > 0)
		{
			UE_LOGF(LogPartialDownloadTest, Warning,
				"  Container load was NOT complete. The on-demand assertions below still apply, "
				"but this run does not cover every container:");

			int32 ReasonLinesSeen = 0;
			for (const FString& Line : PartialLoadLines)
			{
				UE_LOGF(LogPartialDownloadTest, Warning, "    %ls", *Line);

				// Only the grouped reason lines carry a reason; the first entry is the
				// "PARTIAL LOAD: N of M containers failed" header, which names none.
				if (!Line.Contains(TEXT("container(s): "), ESearchCase::CaseSensitive))
				{
					continue;
				}
				++ReasonLinesSeen;

				if (!Line.Contains(UnreadableTocVersionReason, ESearchCase::CaseSensitive))
				{
					UE_LOGF(LogPartialDownloadTest, Error,
						"Containers failed for a reason other than an unreadable TOC version. "
						"-AllowPartialLoad excuses a build this binary is too old to read, not a "
						"failure to fetch or parse content, which is what this test covers.");
					bPassed = false;
				}
			}

			// The allow-list can only excuse a reason it actually read. A partial load whose
			// reasons did not come back through the pipe is unexplained, not excused.
			if (ReasonLinesSeen == 0)
			{
				UE_LOGF(LogPartialDownloadTest, Error,
					"The CLI reported a partial load but no grouped reason lines were captured, "
					"so the failures could not be checked against the one excusable cause.");
				bPassed = false;
			}
		}
	}
	if (LoadedAssets <= 0)
	{
		UE_LOGF(LogPartialDownloadTest, Error, "CLI did not report loading any assets");
		bPassed = false;
	}
	if (OutputSize <= 0)
	{
		UE_LOGF(LogPartialDownloadTest, Error, "CLI wrote no dependency export to %ls", *OutputPath);
		bPassed = false;
	}

	// A container's dependency edges only exist if its header chunk was fetched on demand and
	// decoded, so this is what separates "partial download works" from "the TOCs parsed". The TOCs
	// arrive whole with the metadata, so asset count alone would pass without any chunk ever being
	// fetched.
	if (!bFoundResolvedLine || TotalDeps <= 0 || ResolvedDeps <= 0)
	{
		UE_LOGF(LogPartialDownloadTest, Error,
			"CLI resolved no dependencies - on-demand chunk fetching did not produce usable data");
		bPassed = false;
	}

	// Only clean up after a pass: on a failure the export is the artifact needed to diagnose it.
	if (bPassed && !FParse::Param(FCommandLine::Get(), TEXT("keep-output")) && OutputSize > 0)
	{
		PlatformFile.DeleteFile(*OutputPath);
	}

	if (bPassed)
	{
		UE_LOGF(LogPartialDownloadTest, Display, "=== TEST PASSED ===");
	}
	else
	{
		UE_LOGF(LogPartialDownloadTest, Error, "=== TEST FAILED ===");
		UE_LOGF(LogPartialDownloadTest, Error, "Export left at: %ls", *OutputPath);
	}

	return bPassed;
}
