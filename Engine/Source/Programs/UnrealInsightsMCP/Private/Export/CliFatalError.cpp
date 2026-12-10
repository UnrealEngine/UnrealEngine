// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CliFatalError.h"
#include "UnrealInsightsMCP.h"
#include "Containers/StringConv.h"
#include "CoreGlobals.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformStackWalk.h"
#include "HAL/PlatformTLS.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CString.h"
#include "Misc/OutputDeviceError.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Templates/UniquePtr.h"

#include <atomic>
#include <stdio.h>

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#elif PLATFORM_UNIX || PLATFORM_MAC
#include <signal.h>
#include <unistd.h>
#endif
#if PLATFORM_UNIX
#include "Unix/UnixPlatformCrashContext.h"
#endif

namespace UE::InsightsMCP::CliFatalError
{
	namespace
	{
		bool bReportToLog = false;

		/** The thread that reports the first fatal error; 0 before one. */
		std::atomic<uint32> ReportingThreadId = 0;

		/** Room for a callstack: a report needs no allocation of its own for it. */
		ANSICHAR StackText[64 * 1024];

		enum class EReportRole
		{
			/** The first fatal error: this thread reports it, then ends the process. */
			Report,
			/** Another thread reports one: this one waits for it to end the process. */
			Wait,
			/** A fatal error in this thread's own report: the process ends at once. */
			End,
		};

		EReportRole ClaimReport()
		{
			const uint32 ThisThreadId = FPlatformTLS::GetCurrentThreadId();
			uint32 ReportingId = 0;
			if (ReportingThreadId.compare_exchange_strong(ReportingId, ThisThreadId))
			{
				return EReportRole::Report;
			}
			return ReportingId == ThisThreadId ? EReportRole::End : EReportRole::Wait;
		}

		/** Text on stderr, without the carriage returns of the engine's line ends: stderr adds its own on Windows. */
		void WriteText(const ANSICHAR* Text)
		{
			const ANSICHAR* Start = Text;
			while (*Start != '\0')
			{
				const ANSICHAR* End = Start;
				while (*End != '\0' && *End != '\r')
				{
					++End;
				}
				fwrite(Start, 1, End - Start, stderr);
				Start = *End != '\0' ? End + 1 : End;
			}
		}

		/**
		 * The records made so far, then the error. What stdout still buffers would be lost otherwise: the process ends
		 * without the C runtime's exit, which writes it.
		 */
		void ReportError(const ANSICHAR* Error)
		{
			fflush(stdout);
			fputs("UnrealInsightsMCP: fatal error: ", stderr);
			WriteText(Error);
			fputc('\n', stderr);
			fflush(stderr);
		}

		/** The error's details (its callstack) on stderr, then the error and its details in the -abslog file. */
		void ReportDetails(const ANSICHAR* Error, const ANSICHAR* Details)
		{
			WriteText(Details);
			fflush(stderr);
			if (bReportToLog && GLog != nullptr)
			{
				GLog->Serialize(*FString::Printf(TEXT("Fatal error: %s\n%s"), StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(Error)).Get(),
					StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(Details)).Get()), ELogVerbosity::Error, FName("LogInsightsMCP"));
				GLog->Panic();
			}
		}

		/**
		 * GError: a failed check or verify and a fatal log end here, with GErrorHist (the error, its message and its
		 * callstack). Without a GError, FDebug::ProcessFatalError only passes it to LowLevelOutputDebugString, which writes
		 * to the debugger's output on Windows, not to stderr.
		 */
		class FErrorOutputDevice final : public FOutputDeviceError
		{
		public:
			virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
			{
				// The exit code 3 on Windows and Mac (FPlatformMisc::RequestExit), as FDebug::ProcessFatalError sets it
				// without a GError.
				GIsCriticalError = true;
				switch (ClaimReport())
				{
				case EReportRole::Report:
				{
					FString Text(Message);
					Text.ReplaceInline(TEXT("\r"), TEXT(""));
					Text.TrimEndInline();
					FString Error = Text;
					FString Details;
					int32 LineEnd = INDEX_NONE;
					if (Text.FindChar(TEXT('\n'), LineEnd))
					{
						Error = Text.Left(LineEnd);
						// Without the empty line a check without a message has after its first one.
						Details = Text.Mid(LineEnd + 1);
						while (Details.StartsWith(TEXT("\n")))
						{
							Details.RightChopInline(1);
						}
						Details += TEXT("\n");
					}
					const auto ErrorText = StringCast<UTF8CHAR>(*Error);
					const auto DetailsText = StringCast<UTF8CHAR>(*Details);
					ReportError(reinterpret_cast<const ANSICHAR*>(ErrorText.Get()));
					ReportDetails(reinterpret_cast<const ANSICHAR*>(ErrorText.Get()), reinterpret_cast<const ANSICHAR*>(DetailsText.Get()));
					break;
				}
				case EReportRole::Wait:
					FPlatformProcess::SleepNoStats(10.0f);
					break;
				case EReportRole::End:
					break;
				}
				FPlatformMisc::RequestExit(/*Force*/ true, TEXT("UnrealInsightsMCP CLI fatal error"));
			}

			virtual void HandleError() override
			{
			}
		};

		FErrorOutputDevice ErrorOutputDevice;

#if PLATFORM_WINDOWS
		LONG WINAPI OnUnhandledException(LPEXCEPTION_POINTERS ExceptionInfo)
		{
			const DWORD Code = ExceptionInfo->ExceptionRecord->ExceptionCode;
			switch (ClaimReport())
			{
			case EReportRole::Report:
			{
				void* const Address = ExceptionInfo->ExceptionRecord->ExceptionAddress;
				ANSICHAR Error[128];
				FCStringAnsi::Snprintf(Error, UE_ARRAY_COUNT(Error), "unhandled exception 0x%08X at %p", static_cast<uint32>(Code), Address);
				ReportError(Error);
				StackText[0] = '\0';
				void* const ThreadContext = FWindowsPlatformStackWalk::MakeThreadContextWrapper(ExceptionInfo->ContextRecord, ::GetCurrentThread());
				FPlatformStackWalk::StackWalkAndDump(StackText, UE_ARRAY_COUNT(StackText), Address, ThreadContext);
				FWindowsPlatformStackWalk::ReleaseThreadContextWrapper(ThreadContext);
				ReportDetails(Error, StackText);
				break;
			}
			case EReportRole::Wait:
				::Sleep(10000);
				break;
			case EReportRole::End:
				break;
			}
			// The exception's code, as Windows ends a process on an unhandled exception.
			::TerminateProcess(::GetCurrentProcess(), Code);
			return EXCEPTION_EXECUTE_HANDLER;
		}
#elif PLATFORM_UNIX || PLATFORM_MAC
		/**
		 * The signals of a crash. Not SIGTERM: trace_export_stream's cancel ends the export with it on Linux and Mac
		 * (TerminateProc), also while the export is blocked writing to a full pipe. Nor SIGINT or SIGQUIT, which a user sends.
		 */
		constexpr int FatalSignals[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP, SIGSYS };

		const ANSICHAR* SignalName(int Signal)
		{
			switch (Signal)
			{
			case SIGSEGV: return "SIGSEGV";
			case SIGBUS: return "SIGBUS";
			case SIGILL: return "SIGILL";
			case SIGFPE: return "SIGFPE";
			case SIGABRT: return "SIGABRT";
			case SIGTRAP: return "SIGTRAP";
			case SIGSYS: return "SIGSYS";
			default: return "unknown";
			}
		}

		/** The main thread's stack for the handler, for a stack overflow. Engine threads on Linux have their own (FRunnableThreadUnix). */
		alignas(16) uint8 MainThreadSignalStack[256 * 1024];

		void OnFatalSignal(int Signal, siginfo_t* Info, void* /*Context*/)
		{
			switch (ClaimReport())
			{
			case EReportRole::Report:
			{
				// The report is not async-signal-safe (stdio, the stack walk's symbol lookup): SIGALRM's default action ends
				// the process if the report hangs, as on a lock the crash left held.
				alarm(10);
				ANSICHAR Error[128];
				if ((Signal == SIGSEGV || Signal == SIGBUS) && Info != nullptr)
				{
					FCStringAnsi::Snprintf(Error, UE_ARRAY_COUNT(Error), "signal %d (%s) at address %p", Signal, SignalName(Signal), Info->si_addr);
				}
				else
				{
					FCStringAnsi::Snprintf(Error, UE_ARRAY_COUNT(Error), "signal %d (%s)", Signal, SignalName(Signal));
				}
				ReportError(Error);
				StackText[0] = '\0';
#if PLATFORM_UNIX
				// From the frame the signal interrupted, as the engine's crash handler dumps it: the frames up to this
				// handler's return address, the signal trampoline, are this report's own.
				FUnixCrashContext CrashContext(ECrashContextType::Crash, TEXT(""));
				CrashContext.InitFromSignal(0, nullptr, nullptr);
				CrashContext.FirstCrashHandlerFrame = static_cast<uint64*>(__builtin_return_address(0));
				FPlatformStackWalk::StackWalkAndDump(StackText, UE_ARRAY_COUNT(StackText), /*IgnoreCount*/ 0, &CrashContext);
#else
				FPlatformStackWalk::StackWalkAndDump(StackText, UE_ARRAY_COUNT(StackText), /*IgnoreCount*/ 0);
#endif
				ReportDetails(Error, StackText);
				break;
			}
			case EReportRole::Wait:
				// The reporting thread ends the process, or its alarm does.
				for (;;)
				{
					pause();
				}
			case EReportRole::End:
				break;
			}
			// The signal's default action ends the process, by this signal, as without this handler.
			signal(Signal, SIG_DFL);
			raise(Signal);
		}
#endif
	}

	void Install(bool bLogFile)
	{
		bReportToLog = bLogFile;
		GError = &ErrorOutputDevice;
#if PLATFORM_WINDOWS
		// Engine threads (FRunnableThread, the analysis among them) pass an exception on instead of to the engine's crash
		// reporter, which needs what PreInit sets up: the filter below gets every thread's.
		FPlatformMisc::SetCrashHandlingType(ECrashHandlingType::Disabled);
		::SetUnhandledExceptionFilter(OnUnhandledException);
#elif PLATFORM_UNIX || PLATFORM_MAC
		stack_t SignalStack = {};
		SignalStack.ss_sp = MainThreadSignalStack;
		SignalStack.ss_size = sizeof(MainThreadSignalStack);
		sigaltstack(&SignalStack, nullptr);

		struct sigaction Action = {};
		Action.sa_sigaction = OnFatalSignal;
		Action.sa_flags = SA_SIGINFO | SA_ONSTACK;
		sigemptyset(&Action.sa_mask);
		for (const int Signal : FatalSignals)
		{
			sigaction(Signal, &Action, nullptr);
		}
		// For OnFatalSignal's alarm: a process can inherit SIGALRM ignored, since an ignored signal stays ignored across exec.
		signal(SIGALRM, SIG_DFL);
#endif
	}

	void TriggerTestFatalError()
	{
		const FString Kind = FPlatformMisc::GetEnvironmentVariable(TEXT("UNREAL_INSIGHTS_MCP_TEST_FATAL"));
		if (Kind == TEXT("fatal"))
		{
			LowLevelFatalError(TEXT("UNREAL_INSIGHTS_MCP_TEST_FATAL=fatal"));
		}
		else if (Kind == TEXT("crash"))
		{
			class FCrashRunnable final : public FRunnable
			{
			public:
				virtual uint32 Run() override
				{
					// A pointer the compiler cannot see as null, so the write faults instead of compiling to a trap.
					// The code analysis still sees it (C6011): this null write is the crash the test wants.
					volatile int32* volatile Target = nullptr;
					CA_SUPPRESS(6011);
					*Target = 1;
					return 0;
				}
			};
			FCrashRunnable Runnable;
			const TUniquePtr<FRunnableThread> Thread(FRunnableThread::Create(&Runnable, TEXT("TraceExportTestCrash")));
			Thread->WaitForCompletion();
		}
	}
}
