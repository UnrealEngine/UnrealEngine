// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRTFM/Testing.h"

#if AUTORTFM_ENABLE_TEST_UTILS

#include "BuildMacros.h"

#if AUTORTFM_PLATFORM_WINDOWS
#include "WindowsHeader.h"
#endif
#if AUTORTFM_PLATFORM_LINUX
#include <signal.h>
#include <stdio.h>
#include <string.h>
#endif

namespace AutoRTFM::Testing
{

static TTask<void(const FCrashInfo&)> GCrashHandlerCallback;

#if AUTORTFM_PLATFORM_WINDOWS
AUTORTFM_DISABLE static LONG WINAPI CrashHandler(_EXCEPTION_POINTERS* Info)
{
	const char* Kind = "unknown";
	switch (Info->ExceptionRecord->ExceptionCode)
	{
		case EXCEPTION_ACCESS_VIOLATION:
			Kind = "access violation";
			break;
		case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
			Kind = "array bounds exceeded";
			break;
		case EXCEPTION_DATATYPE_MISALIGNMENT:
			Kind = "datatype misalignment";
			break;
		case EXCEPTION_FLT_DENORMAL_OPERAND:
			Kind = "floating point denormal operand";
			break;
		case EXCEPTION_FLT_DIVIDE_BY_ZERO:
			Kind = "floating point divide by zero";
			break;
		case EXCEPTION_FLT_INEXACT_RESULT:
			Kind = "floating point inexact result";
			break;
		case EXCEPTION_FLT_INVALID_OPERATION:
			Kind = "floating point invalid operation";
			break;
		case EXCEPTION_FLT_OVERFLOW:
			Kind = "floating point overflow";
			break;
		case EXCEPTION_FLT_STACK_CHECK:
			Kind = "floating point stack check";
			break;
		case EXCEPTION_FLT_UNDERFLOW:
			Kind = "floating point underflow";
			break;
		case EXCEPTION_ILLEGAL_INSTRUCTION:
			Kind = "illegal instruction";
			break;
		case EXCEPTION_IN_PAGE_ERROR:
			Kind = "in page error";
			break;
		case EXCEPTION_INT_DIVIDE_BY_ZERO:
			Kind = "integer divide by zero";
			break;
		case EXCEPTION_INT_OVERFLOW:
			Kind = "integer overflow";
			break;
		case EXCEPTION_INVALID_DISPOSITION:
			Kind = "invalid disposition";
			break;
		case EXCEPTION_NONCONTINUABLE_EXCEPTION:
			Kind = "noncontinuable exception";
			break;
		case EXCEPTION_PRIV_INSTRUCTION:
			Kind = "private instruction";
			break;
		case EXCEPTION_STACK_OVERFLOW:
			Kind = "stack overflow";
			break;
		default:
			return EXCEPTION_CONTINUE_SEARCH;
	}
	void* ProgramCounter = nullptr;
#if AUTORTFM_ARCHITECTURE_X64
	ProgramCounter = reinterpret_cast<void*>(Info->ContextRecord->Rip);
#endif  // TODO: ARM64.
	GCrashHandlerCallback(FCrashInfo{.Kind = Kind, .ProgramCounter = ProgramCounter});
	return EXCEPTION_CONTINUE_SEARCH;
}
#endif

#if AUTORTFM_PLATFORM_LINUX
AUTORTFM_DISABLE static void CrashHandler(int Signal, siginfo_t* Info, void* Context)
{
	const char* Kind = strsignal(Signal);
	void* ProgramCounter = __builtin_return_address(0);
	switch (Signal)
	{
		case SIGILL:
		case SIGFPE:
		case SIGSEGV:
		case SIGBUS:
		{
			static char KindWithAddress[512];
			snprintf(KindWithAddress, sizeof(KindWithAddress), "%s (address: %p)", Kind, Info->si_addr);
			Kind = KindWithAddress;
			break;
		}
	}
	GCrashHandlerCallback(FCrashInfo{.Kind = Kind, .ProgramCounter = ProgramCounter});
	signal(SIGABRT, SIG_DFL);
	abort();
}
#endif

void OnCrash(TTask<void(const FCrashInfo&)> Callback)
{
	GCrashHandlerCallback = Callback;

#if AUTORTFM_PLATFORM_WINDOWS
	AddVectoredExceptionHandler(/* call last */ 0, &CrashHandler);
#endif

#if AUTORTFM_PLATFORM_LINUX
	struct sigaction Action = {};
	sigemptyset(&Action.sa_mask);
	Action.sa_flags = SA_SIGINFO;
	Action.sa_sigaction = &CrashHandler;
	sigaction(SIGILL, &Action, NULL);
	sigaction(SIGFPE, &Action, NULL);
	sigaction(SIGBUS, &Action, NULL);
	sigaction(SIGSEGV, &Action, NULL);
	sigaction(SIGSYS, &Action, NULL);
	sigaction(SIGABRT, &Action, NULL);
	sigaction(SIGTRAP, &Action, NULL);
#endif
}

}  // namespace AutoRTFM::Testing

#endif  // AUTORTFM_ENABLE_TEST_UTILS
