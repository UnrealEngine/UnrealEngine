// Copyright Epic Games, Inc. All Rights Reserved.
// A fatal error prints the message and the call stack, then the harness marker
// `HARNESS ABORT <message>`, then aborts. The log file's name: one no other instance of the page holds.

#include "WasmPlatformOutputDevices.h"
#include "WasmStartup.h"
#include "Containers/StringConv.h"
#include "CoreGlobals.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformStackWalk.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CommandLine.h"
#include "Misc/OutputDeviceError.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include <emscripten/emscripten.h>
#include <emscripten/console.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <unistd.h>

// As OutputDeviceFile.cpp: a target that defines ALLOW_LOG_FILE=0 has no log file writer
#ifndef ALLOW_LOG_FILE
	#define ALLOW_LOG_FILE 1
#endif

namespace
{
	class FWasmErrorOutputDevice final : public FOutputDeviceError
	{
	public:
		virtual void Serialize(const TCHAR* Msg, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			FCString::Strncpy(GErrorHist, Msg, UE_ARRAY_COUNT(GErrorHist) - 5);
			FCString::StrncatTruncateDest(GErrorHist, UE_ARRAY_COUNT(GErrorHist), TEXT("\r\n\r\n"));

			ANSICHAR StackTrace[16384] = {};
			FPlatformStackWalk::StackWalkAndDump(StackTrace, sizeof(StackTrace), 1);

			emscripten_err(TCHAR_TO_UTF8(*FString::Printf(TEXT("Fatal error: %s"), Msg)));
			emscripten_err(StackTrace);
			if (GLog)
			{
				GLog->Panic();
			}
			// One line, no newlines, for the harness
			FString Marker = FString::Printf(TEXT("HARNESS ABORT %s"), Msg).Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" "));
			emscripten_out(TCHAR_TO_UTF8(*Marker));
			abort();
		}

		virtual void HandleError() override
		{
			GIsGuarded = false;
			GIsRunning = false;
			GIsCriticalError = true;
			GLogConsole = nullptr;
		}
	};

	/** The chosen log file's probe handle, kept open for the process: on OPFS it holds the file's one writer slot */
	int GHeldLogFd = -1;

	/**
	 * 0 when Path opens for writing, else the errno: EACCES when another instance holds it on OPFS. With bKeep the handle stays
	 * open (GHeldLogFd), so the file stays this instance's from the probe on: closing it until the log writer opened the file
	 * left a gap in which another instance starting at the same moment could take the same name. Within one instance the
	 * writer's own open shares the file (WasmFS keeps one OPFS access handle per file)
	 */
	int TryOpenForWrite(const FString& Path, bool bKeep = false)
	{
		const int Fd = open(TCHAR_TO_UTF8(*Path), O_RDWR | O_CREAT | O_CLOEXEC, 0666);
		if (Fd < 0)
		{
			return errno;
		}
		if (bKeep && GHeldLogFd < 0)
		{
			GHeldLogFd = Fd;
		}
		else
		{
			close(Fd);
		}
		return 0;
	}

	/** The log's file name (no folder) for the page's "Download the log" (Build/Template/wasm-play.js reads globalThis.ueLogFile) */
	void TellPageLogFile(const FString& Path)
	{
		static std::string Name;
		Name = TCHAR_TO_UTF8(*FPaths::GetCleanFilename(Path));
		// wasm64: EM_ASM passes the pointer as a BigInt (UTF8ToString asserts on one)
		MAIN_THREAD_ASYNC_EM_ASM({ globalThis["ueLogFile"] = UTF8ToString(Number($0)); }, Name.c_str());
	}

	/**
	 * Saved on OPFS is shared by every instance of the page on this site, and OPFS gives one sync access handle (one writer)
	 * per file: WasmFS's OPFS backend opens one for each file opened for writing, and createSyncAccessHandle fails
	 * (NoModificationAllowedError, EACCES here) while another instance has it. A reload's old instance lets go of the log when
	 * its workers end, which can be after the new instance starts (UE-410752); a second tab holds it as long as it runs.
	 * So: wait for the file until the old page's workers are gone (HeldWaitSeconds), then take <Base>_2.log (_3, ...), as
	 * FOutputDeviceFile::CreateWriter would, but without its open warnings, also in Shipping (which has no _2 fallback) and
	 * without touching the other instance's file (no backup copy of it either). Prints one Display line when it was held.
	 */
	FString ChooseLogFilename(const FString& Base)
	{
		if (!FWasmStartup::IsSavedOnOpfs())
		{
			return Base;
		}
		// Kept only when the default log file is written: with -NODEFAULTLOG, or in a build without a log file writer
		// (ALLOW_LOG_FILE=0 or NO_LOGGING), nothing takes the file, and a held name would only push other instances to _2 and
		// later (the crash context asks for the name either way)
		const bool bKeep = (ALLOW_LOG_FILE && !NO_LOGGING) && !(FCommandLine::IsInitialized() && FParse::Param(FCommandLine::Get(), TEXT("NODEFAULTLOG")));
		int Error = TryOpenForWrite(Base, bKeep);
		if (Error != EACCES)
		{
			// Free, or a failure that is not a held file: the engine's open reports that itself
			return Base;
		}
		// When a worker of the old page is busy (a pthread in a call or in Atomics.wait) at the navigation, Chrome ends it, and
		// frees its handles, about 2 s after the navigation (measured: 1.95 s). Wait until 2.5 s after this page's navigation
		// (performance.now() on the page), at least 0.25 s: a second tab's instance pays that once, a reload's waits it out
		const double PageSeconds = MAIN_THREAD_EM_ASM_DOUBLE({ return performance.now(); }) / 1000.0;
		const double HeldWaitSeconds = FMath::Max(0.25, 2.5 - PageSeconds);
		const double Start = FPlatformTime::Seconds();
		for (uint32 WaitMs = 10; Error == EACCES && FPlatformTime::Seconds() - Start < HeldWaitSeconds; WaitMs = FMath::Min(WaitMs * 2, 100u))
		{
			usleep(WaitMs * 1000);
			Error = TryOpenForWrite(Base, bKeep);
		}
		const int32 WaitedMs = int32((FPlatformTime::Seconds() - Start) * 1000.0);
		if (Error != EACCES)
		{
			printf("LogWasm: Display: log file %s was open in another instance of this page (a reload's old instance); free after %d ms\n", TCHAR_TO_UTF8(*Base), WaitedMs);
			return Base;
		}
		const FString Stem = FPaths::GetPath(Base) / FPaths::GetBaseFilename(Base);
		for (int32 Index = 2; Index < 10; ++Index)
		{
			const FString Candidate = FString::Printf(TEXT("%s_%d.log"), *Stem, Index);
			if (TryOpenForWrite(Candidate, bKeep) == 0)
			{
				printf("LogWasm: Display: log file %s is open in another instance of this page (another tab; OPFS allows one writer per file, waited %d ms): this instance logs to %s\n",
					TCHAR_TO_UTF8(*Base), WaitedMs, TCHAR_TO_UTF8(*Candidate));
				return Candidate;
			}
		}
		printf("LogWasm: Warning: log file %s and %s_2.log to _9.log are open in other instances of this page: this instance writes no log file\n", TCHAR_TO_UTF8(*Base), TCHAR_TO_UTF8(*Stem));
		return Base;
	}
}

FString FWasmOutputDevices::GetAbsoluteLogFilename()
{
	// Chosen once (the log device, the crash context and others ask again): the first call decides
	static const FString Chosen = []()
	{
		const FString Result = ChooseLogFilename(FPaths::ConvertRelativePathToFull(FGenericPlatformOutputDevices::GetAbsoluteLogFilename()));
		if (!FWasmStartup::IsNode())
		{
			TellPageLogFile(Result);
		}
		return Result;
	}();
	return Chosen;
}

FOutputDeviceError* FWasmOutputDevices::GetError()
{
	static FWasmErrorOutputDevice Singleton;
	return &Singleton;
}
