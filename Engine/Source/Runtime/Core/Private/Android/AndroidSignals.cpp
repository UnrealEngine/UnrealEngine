// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Android/AndroidSignals.h"
#include "Android/AndroidPlatformMisc.h"
#include "Android/AndroidPlatformCrashContext.h"
#include <signal.h>

#if ANDROID_HAS_RTSIGNALS

void UE::Android::Signals::RemoveBionicReservedSignalsFromMask(sigset_t& Mask)
{
	// Match Bionic's filter_reserved_signals policy for masks supplied through
	// sigprocmask: its POSIX timer signal stays blocked, while the remaining
	// private runtime signals must stay deliverable. The kernel applies
	// sigaction::sa_mask directly, so Bionic cannot filter this mask for us.
	sigaddset(&Mask, __SIGRTMIN);
	const int FirstApplicationRealtimeSignal = SIGRTMIN;
	for (int Signal = __SIGRTMIN + 1; Signal < FirstApplicationRealtimeSignal; ++Signal)
	{
		sigdelset(&Mask, Signal);
	}
}

namespace
{
	const ANSICHAR* SignedCodeToString(int Code)
	{
		if (Code >= 0)
		{
			return FAndroidCrashContext::ItoANSI(static_cast<uint64>(Code), 10, 0);
		}

		static ANSICHAR Buffer[32];
		Buffer[0] = '-';
		const uint64 Magnitude = static_cast<uint64>(-static_cast<int64>(Code));
		FCStringAnsi::Strncpy(Buffer + 1, FAndroidCrashContext::ItoANSI(Magnitude, 10, 0), UE_ARRAY_COUNT(Buffer) - 1);
		return Buffer;
	}

	const char* SignalToString(int32 Signal)
	{
		switch (Signal)
		{
			case SIGILL: return "SIGILL";
			case SIGFPE: return "SIGFPE";
			case SIGBUS: return "SIGBUS";
			case SIGSEGV: return "SIGSEGV";
			case SIGSYS: return "SIGSYS";
			case SIGABRT: return "SIGABRT";
			case SIGTRAP: return "SIGTRAP";
			default: return FAndroidCrashContext::ItoANSI(Signal, 16, 16);
		}
	}
}

bool UE::Android::Signals::ShouldRefaultSignal(int Signal, const siginfo* Info)
{
	if (Info == nullptr || Info->si_code <= 0)
	{
		// User-generated and queued signals do not identify a faulting
		// instruction that will reproduce the signal when resumed.
		return false;
	}

	switch (Signal)
	{
		case SIGILL:
			switch (Info->si_code)
			{
				case ILL_ILLOPC:
				case ILL_ILLOPN:
				case ILL_ILLADR:
				case ILL_ILLTRP:
				case ILL_PRVOPC:
				case ILL_PRVREG:
				case ILL_COPROC:
				case ILL_BADSTK:
#ifdef ILL_BADIADDR
				case ILL_BADIADDR:
#endif
					return true;
				default:
					return false;
			}

		case SIGFPE:
			switch (Info->si_code)
			{
				case FPE_INTDIV:
				case FPE_INTOVF:
				case FPE_FLTDIV:
				case FPE_FLTOVF:
				case FPE_FLTUND:
				case FPE_FLTRES:
				case FPE_FLTINV:
				case FPE_FLTSUB:
#ifdef FPE_FLTUNK
				case FPE_FLTUNK:
#endif
#ifdef FPE_CONDTRAP
				case FPE_CONDTRAP:
#endif
					return true;
				default:
					return false;
			}

		case SIGBUS:
			switch (Info->si_code)
			{
				case BUS_ADRALN:
				case BUS_ADRERR:
				case BUS_OBJERR:
#ifdef BUS_MCEERR_AR
				case BUS_MCEERR_AR:
#endif
					return true;
				// BUS_MCEERR_AO is asynchronous and must not refault.
				default:
					return false;
			}

		case SIGSEGV:
			switch (Info->si_code)
			{
				case SEGV_MAPERR:
				case SEGV_ACCERR:
#ifdef SEGV_BNDERR
				case SEGV_BNDERR:
#endif
#ifdef SEGV_PKUERR
				case SEGV_PKUERR:
#endif
#ifdef SEGV_ACCADI
				case SEGV_ACCADI:
#endif
#ifdef SEGV_ADIPERR
				case SEGV_ADIPERR:
#endif
#ifdef SEGV_MTESERR
				case SEGV_MTESERR:
#endif
#ifdef SEGV_CPERR
				case SEGV_CPERR:
#endif
					return true;
				// SEGV_ADIDERR and SEGV_MTEAERR are asynchronous.
				default:
					return false;
			}

		// SIGSYS from SECCOMP_RET_TRAP resumes after the syscall. SIGTRAP is not
		// portable: for example, x86 saves the PC after a breakpoint instruction.
		case SIGSYS:
		case SIGTRAP:
		case SIGABRT:
		default:
			return false;
	}
}

const ANSICHAR* FAndroidMisc::CodeToString(int Signal, int si_code)
{
	switch (si_code)
	{
		case SI_USER: return "SI_USER";
		case SI_QUEUE: return "SI_QUEUE";
		case SI_TIMER: return "SI_TIMER";
		case SI_MESGQ: return "SI_MESGQ";
		case SI_ASYNCIO: return "SI_ASYNCIO";
		case SI_SIGIO: return "SI_SIGIO";
		case SI_TKILL: return "SI_TKILL";
	}

	switch (Signal)
	{
		case SIGILL:
			switch (si_code)
			{
				case ILL_ILLOPC: return "ILL_ILLOPC";
				case ILL_ILLOPN: return "ILL_ILLOPN";
				case ILL_ILLADR: return "ILL_ILLADR";
				case ILL_ILLTRP: return "ILL_ILLTRP";
				case ILL_PRVOPC: return "ILL_PRVOPC";
				case ILL_PRVREG: return "ILL_PRVREG";
				case ILL_COPROC: return "ILL_COPROC";
				case ILL_BADSTK: return "ILL_BADSTK";
			}
			break;
		case SIGFPE:
			switch (si_code)
			{
				case FPE_INTDIV: return "FPE_INTDIV";
				case FPE_INTOVF: return "FPE_INTOVF";
				case FPE_FLTDIV: return "FPE_FLTDIV";
				case FPE_FLTOVF: return "FPE_FLTOVF";
				case FPE_FLTUND: return "FPE_FLTUND";
				case FPE_FLTRES: return "FPE_FLTRES";
				case FPE_FLTINV: return "FPE_FLTINV";
				case FPE_FLTSUB: return "FPE_FLTSUB";
			}
			break;
		case SIGBUS:
			switch (si_code)
			{
				case BUS_ADRALN: return "BUS_ADRALN";
				case BUS_ADRERR: return "BUS_ADRERR";
				case BUS_OBJERR: return "BUS_OBJERR";
			}
			break;
		case SIGSEGV:
			switch (si_code)
			{
				case SEGV_MAPERR: return "SEGV_MAPERR";
				case SEGV_ACCERR: return "SEGV_ACCERR";
			}
			break;
	}
	return SignedCodeToString(si_code);
}

FString FAndroidMisc::GetFatalSignalMessage(int Signal, siginfo* Info)
{
	const int MessageSize = 255;
	char AnsiMessage[MessageSize];
	FCStringAnsi::Strncpy(AnsiMessage, "Caught signal : ", MessageSize);
	FCStringAnsi::Strcat(AnsiMessage, SignalToString(Signal));
	FCStringAnsi::Strcat(AnsiMessage, " (");
	FCStringAnsi::Strcat(AnsiMessage, CodeToString(Signal, Info->si_code));
	FCStringAnsi::Strcat(AnsiMessage, ")");
	switch (Signal)
	{
		case SIGILL:
		case SIGFPE:
		case SIGSEGV:
		case SIGBUS:
		case SIGTRAP:
			FCStringAnsi::Strcat(AnsiMessage, " fault address 0x");
			FCStringAnsi::Strcat(AnsiMessage, FAndroidCrashContext::ItoANSI((uintptr_t)Info->si_addr, 16, 16));
			break;
	}

	return ANSI_TO_TCHAR(AnsiMessage);
}

#endif // ANDROID_HAS_RTSIGNALS
