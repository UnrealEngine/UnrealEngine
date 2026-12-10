// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	AndroidSignals.h
=============================================================================*/
#include "Android/AndroidPlatformMisc.h"
#include "CoreGlobals.h"
#include "HAL/PlatformProcess.h"
#include <sys/syscall.h>

#pragma once

#if ANDROID_HAS_RTSIGNALS

#define THREAD_CALLSTACK_GENERATOR SIGRTMIN + 5
#define FATAL_SIGNAL_FWD SIGRTMIN + 6
#define THREADBACKTRACE_SIGNAL_FWD SIGRTMIN + 7

/*
	This is a helper class that attempts to avoid android's limited signal stack size by
	using a thread that waits indefinitely and is woken to only process signals.
	'Target' signals are caught and forwarded to the waiting thread.
	The forwarded signal runs on the waiting thread calling Derived::HandleTargetSignal() with the originating signal's parameters.

	The crash handler therefore, does not run on the same thread that originally received the target signal.

	Note, to avoid the requirement of suspending the thread while backgrounding
	(and therefore missing signals), the thread waits indefinitely in sigsuspend.
*/

extern float GAndroidSignalTimeOut;

namespace UE::Android::Signals
{
	void RemoveBionicReservedSignalsFromMask(sigset_t& Mask);
	bool ShouldRefaultSignal(int Signal, const siginfo* Info);
}

template<typename Derived>
class FSignalHandler
{
protected:
	enum class ESignalType : int32 { Signal, Exit };
	enum class ESignalThreadStatus : int32 { NotInitialized, Ready, Starting, Busy, Complete, Exited };
	enum class EForwardSignalResult : int32 { Completed, SendFailed, TimedOut };

	static void Init(
		int ForwardingSignal,
		const int32* SignalsToBlockWhileIdle = nullptr,
		int32 NumSignalsToBlockWhileIdle = 0,
		const int32* SignalsToUnblockDuringHandling = nullptr,
		int32 NumSignalsToUnblockDuringHandling = 0)
	{
		check(ForwardingSignalType == -1);
		check(SignalThreadStatus == (int32)ESignalThreadStatus::NotInitialized);

		ForwardingSignalType = ForwardingSignal;

		// Start with the creating thread's inherited mask so platform signal policy is
		// preserved. Keep SIGQUIT blocked because Android/ART reserves it for the
		// Signal Catcher ANR path. Target signals are blocked while this thread is
		// idle. The dedicated forwarding signal is explicitly removed from that mask.
		sigprocmask(SIG_SETMASK, nullptr, &IdleWaitMask);
		sigaddset(&IdleWaitMask, SIGQUIT);
		for (int32 SignalIndex = 0; SignalIndex < NumSignalsToBlockWhileIdle; ++SignalIndex)
		{
			sigaddset(&IdleWaitMask, SignalsToBlockWhileIdle[SignalIndex]);
		}

		// Derived handlers may select a subset of those target signals to allow
		// temporarily while forwarded work is running.
		bHasSignalsToUnblockDuringForwarding = NumSignalsToUnblockDuringHandling > 0;
		sigemptyset(&SignalsToUnblockDuringForwarding);
		for (int32 SignalIndex = 0; SignalIndex < NumSignalsToUnblockDuringHandling; ++SignalIndex)
		{
			sigaddset(&SignalsToUnblockDuringForwarding, SignalsToUnblockDuringHandling[SignalIndex]);
		}
		sigdelset(&IdleWaitMask, ForwardingSignalType);
		pthread_t SignalHandlerThread;

		pthread_attr_t otherAttr;
		pthread_attr_init(&otherAttr);
		pthread_attr_setdetachstate(&otherAttr, PTHREAD_CREATE_DETACHED);
		const size_t StackSize = 256 * 1024;
		bool bStackSizeSuccess = (pthread_attr_setstacksize(&otherAttr, StackSize) == 0);
		UE_CLOGF(!bStackSizeSuccess, LogAndroid, Error, "Failed to set signal thread stack size.");

		bool bThreadCreated = pthread_create(&SignalHandlerThread, &otherAttr, ThreadFunc, nullptr) == 0;
		UE_CLOGF(!bThreadCreated, LogAndroid, Fatal, "Failed to create signal handler");

		while (FPlatformAtomics::AtomicRead(&SignalThreadStatus) != (int32)ESignalThreadStatus::Ready)
		{
			FPlatformProcess::SleepNoStats(0);
		}

		struct sigaction ActionForForwardSignal;

		FMemory::Memzero(ActionForForwardSignal);
		sigfillset(&ActionForForwardSignal.sa_mask);
		UE::Android::Signals::RemoveBionicReservedSignalsFromMask(ActionForForwardSignal.sa_mask);
		ActionForForwardSignal.sa_flags = SA_SIGINFO | SA_RESTART;
		ActionForForwardSignal.sa_sigaction = &OnForwardedTargetSignal;
		sigaction(ForwardingSignalType, &ActionForForwardSignal, &PreviousActionForForwardSignal);
	}

	static void Release()
	{
		if (ForwardingSignalType != -1)
		{
			SendExitSignal();
			while (FPlatformAtomics::AtomicRead(&SignalThreadStatus) != (int32)ESignalThreadStatus::Exited)
			{
				FPlatformProcess::SleepNoStats(0);
			}

			sigaction(ForwardingSignalType, &PreviousActionForForwardSignal, nullptr);

			SignalThreadStatus = (int32)ESignalThreadStatus::NotInitialized;
			ForwardingThreadID = 0xffffffff;
			ForwardingSignalType = -1;
		}
	}

	/**
	 * Forwards a target signal to the dedicated handler thread.
	 *
	 * @return Completed when the forwarded handler completed, SendFailed when the
	 * forwarding signal could not be sent, or TimedOut when handling timed out.
	 * A timeout terminates the process when bExitOnTimeout is true. When false,
	 * the caller must terminate and must not reuse the reserved forwarding handler.
	 */
	static EForwardSignalResult ForwardSignal(
		int InSignal,
		siginfo* InInfo,
		void* InContext,
		bool bExitOnTimeout = true)
	{
		// This pre-existing reservation wait is intentionally unbounded. A stale
		// state means ownership of the forwarding thread is unknown; avoid adding
		// another recovery path which could interfere with work already in flight.
		while (FPlatformAtomics::InterlockedCompareExchange(&SignalThreadStatus, (int32)ESignalThreadStatus::Starting, (int32)ESignalThreadStatus::Ready) != (int32)ESignalThreadStatus::Ready)
		{
			FPlatformProcess::SleepNoStats(0.0f);
		}
		SignalParams.Signal = InSignal;
		SignalParams.ThreadID = FPlatformTLS::GetCurrentThreadId();
		SignalParams.Info = InInfo;
		SignalParams.Context = InContext;

		// On Android this is a full compiler/CPU barrier. The forwarding signal is sent only
		// after it, so its handler cannot run before SignalParams has been published. The
		// Ready-to-Starting reservation prevents another producer from overwriting the params,
		// and this originating thread waits below, keeping Info and Context alive for the reader.
		FPlatformMisc::MemoryBarrier();

		if (SendSignal((int)ESignalType::Signal))
		{
			if (!WaitForSignalHandlerToFinish())
			{
				if (bExitOnTimeout)
				{
					exit(0);
				}
				return EForwardSignalResult::TimedOut;
			}
			return EForwardSignalResult::Completed;
		}

		// did not send, thread not available... set status to ready.
		FPlatformAtomics::AtomicStore(&SignalThreadStatus, (int32)ESignalThreadStatus::Ready);
		return EForwardSignalResult::SendFailed;
	}

	static bool IsForwardingThread()
	{
		return FPlatformTLS::GetCurrentThreadId() == ForwardingThreadID;
	}

	static bool SendSignalToForwardingThread(int Signal)
	{
		return syscall(SYS_tgkill, syscall(SYS_getpid), ForwardingThreadID, Signal) == 0;
	}

private:
	static void* ThreadFunc(void* param)
	{
		ForwardingThreadID = FPlatformTLS::GetCurrentThreadId();

		// Preserve Android's inherited signal mask and block target signals while
		// idle. Do not use pause(), whose empty sigsuspend mask temporarily makes
		// the thread eligible for process-directed signals such as SIGQUIT.
		sigprocmask(SIG_SETMASK, &IdleWaitMask, nullptr);

		FPlatformAtomics::AtomicStore(&SignalThreadStatus, (int32)ESignalThreadStatus::Ready);
		for (;;)
		{
			sigsuspend(&IdleWaitMask);
		}
	}

	static bool SendSignal(int SignalType)
	{
		siginfo_t info;
		memset(&info, 0, sizeof(siginfo_t));
		info.si_signo = ForwardingSignalType;
		info.si_code = SI_QUEUE;
		info.si_pid = syscall(SYS_getpid);
		info.si_uid = syscall(SYS_getuid);
		info.si_value.sival_int = SignalType;

		// Avoid using sigqueue here as if the ThreadId is already blocked and in a signal handler
		// sigqueue will try a different thread signal handler and report the wrong callstack
		return syscall(SYS_rt_tgsigqueueinfo, info.si_pid, ForwardingThreadID, ForwardingSignalType, &info) == 0;
	}

	static bool SendExitSignal()
	{
		// enqueue a signal to exit the signal thread.
		return SendSignal((int)ESignalType::Exit);
	}

	/** @return true when the forwarded handler completed, or false when it timed out. */
	static bool WaitForSignalHandlerToFinish()
	{
		const float PollInterval = 0.01f;
		float CurrentWaitTime = 0.0f;

		while (FPlatformAtomics::InterlockedCompareExchange(&SignalThreadStatus, (int32)ESignalThreadStatus::Ready, (int32)ESignalThreadStatus::Complete) != (int32)ESignalThreadStatus::Complete)
		{
			// have we timed out?
			if (CurrentWaitTime > GAndroidSignalTimeOut)
			{
				return false;
			}
			FPlatformProcess::SleepNoStats(PollInterval);
			CurrentWaitTime += PollInterval;
		}
		return true;
	}

	static void OnForwardedTargetSignal(int Signal, siginfo* Info, void* Context)
	{
		FPlatformAtomics::AtomicStore(&SignalThreadStatus, (int32)ESignalThreadStatus::Busy);

		if (Info->si_value.sival_int == (int)ESignalType::Exit)
		{
			FPlatformAtomics::AtomicStore(&SignalThreadStatus, (int32)ESignalThreadStatus::Exited);
			pthread_exit(0);
			return;
		}

		// The idle mask blocks the selected target signals. Temporarily allow only
		// the signals selected by the derived handler while forwarded work runs.
		if (bHasSignalsToUnblockDuringForwarding)
		{
			// This is temporary. When this handler returns, the signal trampoline's
			// rt_sigreturn restores the IdleWaitMask saved in the signal frame.
			// See Linux sigreturn(2): https://man7.org/linux/man-pages/man2/sigreturn.2.html
			sigprocmask(SIG_UNBLOCK, &SignalsToUnblockDuringForwarding, nullptr);
		}
		Derived::HandleTargetSignal(SignalParams.Signal, SignalParams.Info, SignalParams.Context, SignalParams.ThreadID);
		FPlatformAtomics::AtomicStore(&SignalThreadStatus, (int32)ESignalThreadStatus::Complete);
	}

	struct FSignalParams
	{
		int Signal;
		uint32 ThreadID;
		siginfo* Info;
		void* Context;
	};

	static FSignalParams SignalParams;
	static int32 SignalThreadStatus;
	static uint32 ForwardingThreadID;
	static int32 ForwardingSignalType;
	static struct sigaction PreviousActionForForwardSignal;
	static bool bHasSignalsToUnblockDuringForwarding;
	// Mask used by the forwarding thread while waiting for ForwardingSignalType.
	// It preserves the inherited platform mask and blocks configured target signals.
	static sigset_t IdleWaitMask;
	static sigset_t SignalsToUnblockDuringForwarding;
};
#endif
