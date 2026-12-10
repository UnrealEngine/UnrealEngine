// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTestPerfCapture.h"

#if CSV_PROFILER

#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Logging/StructuredLog.h"
#include "Misc/AutomationTest.h"
#include "Misc/Crc.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogAutomationPerfCapture, Log, All);

namespace UE::AutomationTest::PerfCapture
{
	static bool bCapturePerfMetrics = false;
	static FAutoConsoleVariableRef CVarAutomationCapturePerfMetrics(
		TEXT("Automation.CapturePerfMetrics"),
		bCapturePerfMetrics,
		TEXT("Wrap each non-smoke test that does latent work in a CSV Profiler capture, written to Saved/Profiling/CSV/Automation"));

	/** True while automation has a capture request outstanding that nothing has yet closed. */
	static bool bOwnsCapture = false;

	/** The profiler's capture id sampled immediately before the request. */
	static FGuid CaptureIdBeforeRequest;

	/** Frames to wait for the profiler to act on a queued capture command before giving up. */
	static constexpr int32 MaxHandshakeFrames = 600;

	/** Longest filename produced, before the extension the profiler appends. */
	static constexpr int32 MaxFileNameLength = 100;

	/** Characters taken by the '_' and 8 hex digits appended to a name that had to be shortened. */
	static constexpr int32 FileNameHashLength = 9;

	static FString GetDirectory()
	{
		return FPaths::ProfilingDir() / TEXT("CSV/Automation");
	}

	/** Empties the capture directory so captures from an earlier run are not collected as part of this one. */
	static void ClearDirectory(const FString& Directory)
	{
		if (!IFileManager::Get().DirectoryExists(*Directory))
		{
			return;
		}

		if (IFileManager::Get().DeleteDirectory(*Directory, /*bRequireExists*/ false, /*bTree*/ true))
		{
			UE_LOGF(LogAutomationPerfCapture, Display, "Cleared perf capture directory %ls", *Directory);
		}
		else
		{
			UE_LOGF(LogAutomationPerfCapture, Warning, "Could not clear perf capture directory %ls. Captures from an earlier run may be collected as part of this one.", *Directory);
		}
	}

	/** Holds the test until the profiler has actually started the capture RequestCapture asked for. */
	class FBeginCaptureCommand : public IAutomationLatentCommand
	{
	public:
		explicit FBeginCaptureCommand(const FString& InFullTestPath)
			: FullTestPath(InFullTestPath)
		{}

		virtual bool Update() override
		{
			if (!bOwnsCapture)
			{
				return true;
			}

			// Hold the test until the profiler has opened the capture.
			if (FCsvProfiler::IsCapturing() && FCsvProfiler::Get()->GetCsvID() != CaptureIdBeforeRequest)
			{
				return true;
			}

			if (!FCsvProfiler::Get()->IsStartCapturePending())
			{
				UE_LOGF(LogAutomationPerfCapture, Warning, "Perf capture could not be opened for %ls. Continuing without one.", *FullTestPath);
				Abandon();
				return true;
			}

			if (++WaitedFrames >= MaxHandshakeFrames)
			{
				UE_LOGF(LogAutomationPerfCapture, Warning, "Perf capture never opened for %ls after %d frames. Continuing without one.", *FullTestPath, WaitedFrames);
				Abandon();
				return true;
			}

			return false;
		}

	private:
		FString FullTestPath;
		int32 WaitedFrames = 0;
	};

	/** Ends the capture, then holds the test open until the profiler has finished writing it. */
	class FEndCaptureCommand : public IAutomationLatentCommand
	{
	public:
		virtual bool Update() override
		{
			if (!bRequested)
			{
				bRequested = true;

				if (!bOwnsCapture)
				{
					return true;
				}
				bOwnsCapture = false;

				FCsvProfiler::Get()->EndCapture();
				return false;
			}

			if (!FCsvProfiler::IsCapturing() && !FCsvProfiler::Get()->IsWritingFile())
			{
				return true;
			}

			if (++WaitedFrames >= MaxHandshakeFrames)
			{
				UE_LOGF(LogAutomationPerfCapture, Warning, "Perf capture did not finish writing after %d frames. Continuing; the file may be incomplete.", WaitedFrames);
				return true;
			}

			return false;
		}

	private:
		bool bRequested = false;
		int32 WaitedFrames = 0;
	};

	bool IsEnabled()
	{
		if (!bCapturePerfMetrics)
		{
			return false;
		}

		static const bool bDirectoryUsable = []
		{
			const FString Directory = GetDirectory();
			ClearDirectory(Directory);

			if (IFileManager::Get().MakeDirectory(*Directory, /*Tree*/ true))
			{
				return true;
			}

			UE_LOGF(LogAutomationPerfCapture, Warning, "Could not create perf capture directory %ls. Perf captures are disabled for this run.", *Directory);
			return false;
		}();

		return bDirectoryUsable;
	}

	void RequestCapture(const FString& FullTestPath)
	{
		FCsvProfiler* CsvProfiler = FCsvProfiler::Get();

		// Leave a capture owned by Gauntlet or -csvCaptureFrames alone.
		// Ending it would truncate their file.
		bOwnsCapture = !FCsvProfiler::IsCapturing()
			&& !CsvProfiler->IsWritingFile()
			&& !CsvProfiler->IsEndCapturePending()
			&& !CsvProfiler->IsStartCapturePending();
		if (!bOwnsCapture)
		{
			UE_LOGF(LogAutomationPerfCapture, Warning, "Perf capture skipped for %ls: the CSV profiler is busy with another capture, or is still finishing one.", *FullTestPath);
			return;
		}

		CaptureIdBeforeRequest = CsvProfiler->GetCsvID();

		FCsvProfiler::SetNonPersistentMetadata(TEXT("testname"), *FullTestPath);
		CsvProfiler->BeginCapture(/*NumFramesToCapture*/ -1, GetDirectory(), MakeFileName(FullTestPath));
	}

	void Abandon()
	{
		if (!bOwnsCapture)
		{
			return;
		}
		bOwnsCapture = false;

		// Metadata set for a capture that never opened would otherwise stay in the profiler's non-persistent map and be stamped onto whoever captures next.
		FCsvProfiler::SetNonPersistentMetadata(TEXT("testname"), nullptr);
		FCsvProfiler::Get()->EndCapture();
	}

	FString MakeFileName(const FString& FullTestPath)
	{
		FString FileName = FPaths::MakeValidFileName(FullTestPath, TEXT('_'));
		FileName.ReplaceInline(TEXT("."), TEXT("_"));
		FileName.ReplaceInline(TEXT(" "), TEXT("_"));

		if (FileName.Len() > MaxFileNameLength)
		{
			FileName = FString::Printf(TEXT("%s_%08x"),
				*FileName.Left(MaxFileNameLength - FileNameHashLength),
				FCrc::StrCrc32(*FullTestPath));
		}

		return FileName;
	}

	TSharedRef<IAutomationLatentCommand> CreateBeginCommand(const FString& FullTestPath)
	{
		return MakeShared<FBeginCaptureCommand>(FullTestPath);
	}

	TSharedRef<IAutomationLatentCommand> CreateEndCommand()
	{
		return MakeShared<FEndCaptureCommand>();
	}
}

#endif // CSV_PROFILER
