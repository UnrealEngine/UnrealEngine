// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"

#define ENABLE_MT_DETECTOR DO_CHECK

#if ENABLE_MT_DETECTOR

#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "HAL/PlatformTLS.h"
#include "HAL/PreprocessorHelpers.h"
#include "HAL/PlatformStackWalk.h"
#include "Misc/Build.h"
#include "AutoRTFM.h"
#include <atomic>

struct FRWAccessDetector;
class FMRSWRecursiveAccessDetector;

namespace UE::Private
{
	class FMTAccessDetectorSuppressCheckFailuresForUnitTests;
	class FMTAccessDetectorRaceReportScope;

	class FMTAccessDetectorOptions
	{
	private:
		/**
		 * For testing purposes, we can suppress check-failures when access violations are detected. 
		 * Instead, the relevant access methods will just return false.
		 */
		static CORE_API bool bSuppressCheckFailure;

		/** @return bSuppressCheckFailure, to use as the condition of the check/ensure that reports a race. Lets the unit tests see the report. */
		AUTORTFM_OPEN static CORE_API bool SuppressCheckFailure();

		friend struct ::FRWAccessDetector;
		friend class ::FMRSWRecursiveAccessDetector;
		friend class ::UE::Private::FMTAccessDetectorRaceReportScope;
		friend class ::UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests;
	};

	/**
	 * Race reports are exclusive. A thread that has detected a race takes this scope to report it, and reports it only if the racing
	 * access is still acquired at this point, while its own access is acquired too. From there the racing access can't be released
	 * before the report is done: its thread detects the race too when releasing it, and waits for this scope. This is what keeps both
	 * threads at their racing accesses until their callstacks are captured.
	 *
	 * A thread doesn't wait for a report made by an ensure for more than "core.MTAccessDetector.MaxRaceReportWaitTime" seconds, as
	 * the report can need what this thread owns. Such a report says so, rather than showing the callstack of a thread that isn't at
	 * its racing access anymore. There is no limit to wait for a check, which is fatal or stops in a debugger.
	 */
	class AUTORTFM_OPEN FMTAccessDetectorRaceReportScope
	{
	public:
		CORE_API FMTAccessDetectorRaceReportScope();
		CORE_API ~FMTAccessDetectorRaceReportScope();

		/** Fires the check that reports a race. Not inline to keep the accesses that call it small. */
		CORE_API void ReportRace(const TCHAR* Message) const;

		/**
		 * @return whether a race is being reported, by any thread and on any detector.
		 * Sequentially consistent, see `FMRSWRecursiveAccessDetector::ReleaseReadAccess`.
		 */
		UE_FORCEINLINE_HINT static bool IsRaceReported()
		{
			return ReportingThreadId.load(std::memory_order_seq_cst) != 0;
		}

		UE_NONCOPYABLE(FMTAccessDetectorRaceReportScope);

	private:
		/** the id + 1 of the thread that reports a race, 0 if none */
		static CORE_API std::atomic<uint32> ReportingThreadId;

		/** false if the wait for the report of another thread was given up */
		bool bExclusive = false;
	};
}

/**
 * Read write multithread access detector, will check on concurrent write/write and read/write access, but will not on concurrent read access.
 * Note this detector is not re-entrant, see FRWRecursiveAccessDetector and FRWFullyRecursiveAccessDetector. 
 * But FRWAccessDetector should be the default one to start with.
 */
struct FRWAccessDetector
{
public:

	FRWAccessDetector()
		: AtomicValue(0)
		{}

	~FRWAccessDetector()
	{
		checkf(AtomicValue.load(std::memory_order_relaxed) == 0, TEXT("Detector cannot be destroyed while other threads access it"));
	}

	FRWAccessDetector(FRWAccessDetector&& Other)
	{
		checkf(Other.AtomicValue.load(std::memory_order_relaxed) == 0, TEXT("Detector cannot be \"moved out\" while other threads access it"));
	}

	FRWAccessDetector& operator=(FRWAccessDetector&& Other)
	{
		checkf(AtomicValue.load(std::memory_order_relaxed) == 0, TEXT("Detector cannot be modified while other threads access it"));
		checkf(Other.AtomicValue.load(std::memory_order_relaxed) == 0, TEXT("Detector cannot be \"moved out\" while other threads access it"));
		return *this;
	}

	FRWAccessDetector(const FRWAccessDetector& Other)
	{
		checkf(Other.AtomicValue.load(std::memory_order_relaxed) == 0, TEXT("Detector cannot be copied while other threads access it"));
	}

	FRWAccessDetector& operator=(const FRWAccessDetector& Other)
	{
		checkf(AtomicValue.load(std::memory_order_relaxed) == 0, TEXT("Detector cannot be modified while other threads access it"));
		checkf(Other.AtomicValue.load(std::memory_order_relaxed) == 0, TEXT("Detector cannot be copied while other threads access it"));
		return *this;
	}

	/**
	 * Acquires read access, will check if there are any writers
	 * @return true if no errors were detected
	 */
	inline bool AcquireReadAccess() const
	{
		const bool ErrorDetected = (AtomicValue.fetch_add(1, std::memory_order_relaxed) & WriterBits) != 0;
		if (UNLIKELY(ErrorDetected))
		{
			// if the writer is gone, it has reported the race when releasing its access
			UE::Private::FMTAccessDetectorRaceReportScope RaceReportScope;
			if ((AtomicValue.load(std::memory_order_relaxed) & WriterBits) != 0)
			{
				RaceReportScope.ReportRace(TEXT("Acquiring a read access while there is already a write access"));
			}
		}
		return !ErrorDetected;
	}

	/**
	 * Releases read access, will check if there are any writers
	 * @return true if no errors were detected
	 */
	inline bool ReleaseReadAccess() const
	{
		const bool ErrorDetected = (AtomicValue.fetch_sub(1, std::memory_order_relaxed) & WriterBits) != 0;
		if (UNLIKELY(ErrorDetected))
		{
			// the writer has reported the race, or is reporting it: it has acquired its access from inside its race report if this
			// reader was there. this reader can't leave before the report is done
			UE::Private::FMTAccessDetectorRaceReportScope RaceReportScope;
		}
		return !ErrorDetected;
	}

	/** 
	 * Acquires write access, will check if there are readers or other writers
	 * @return true if no errors were detected
	 */
	inline bool AcquireWriteAccess() const
	{
		uint32 ExpectedValue = 0;
		if (LIKELY(AtomicValue.compare_exchange_strong(ExpectedValue, WriterIncrementValue, std::memory_order_relaxed)))
		{
			return true;
		}

		// the write access is acquired from inside the race report, and after the racing accesses for sure: these can't be released
		// before the report is done, as their threads wait for it when they see this write access
		UE::Private::FMTAccessDetectorRaceReportScope RaceReportScope;
		const bool ErrorDetected = AtomicValue.fetch_add(WriterIncrementValue, std::memory_order_relaxed) != 0;
		if (ErrorDetected)
		{
			RaceReportScope.ReportRace(TEXT("Acquiring a write access while there are ongoing read or write access"));
		}
		return !ErrorDetected;
	}

	/** 
	 * Releases write access, will check if there are readers or other writers
	 * @return true if no errors were detected
	 */
	inline bool ReleaseWriteAccess() const
	{
		uint32 ExpectedValue = WriterIncrementValue;
		if (LIKELY(AtomicValue.compare_exchange_strong(ExpectedValue, 0, std::memory_order_relaxed)))
		{
			return true;
		}

		// the race is reported with the write access still acquired: the racing accesses can't be released before the report is done,
		// as their threads wait for it when they see this write access
		UE::Private::FMTAccessDetectorRaceReportScope RaceReportScope;
		bool ErrorDetected = false;
		uint32 Value = AtomicValue.load(std::memory_order_relaxed);
		do
		{
			if (Value != WriterIncrementValue)
			{
				ErrorDetected = true;
				RaceReportScope.ReportRace(TEXT("Another thread asked to have a read or write access during this write access"));
			}
		}
		while (!AtomicValue.compare_exchange_weak(Value, Value - WriterIncrementValue, std::memory_order_relaxed));
		return !ErrorDetected;
	}

	/**
	 * Upgrades a previously taken `AcquireReadAccess` to `AcquireWriteAccess`, and will check if there are other readers or writers
	 * @return true if no errors were detected
	 */
	inline bool UpgradeReadAccessToWriteAccess() const
	{
		uint32 ExpectedValue = 1;
		if (LIKELY(AtomicValue.compare_exchange_strong(ExpectedValue, WriterIncrementValue, std::memory_order_relaxed)))
		{
			return true;
		}

		// the write access is acquired from inside the race report, see `AcquireWriteAccess`
		UE::Private::FMTAccessDetectorRaceReportScope RaceReportScope;
		const bool bErrorDetected = AtomicValue.fetch_add(WriterIncrementValue, std::memory_order_relaxed) != 1;

		if (UNLIKELY(bErrorDetected))
		{
			RaceReportScope.ReportRace(TEXT("Upgrading a write access while there are ongoing read or write access"));
			return false;
		}

		// Since we now hold the write lock, we can remove the read lock access we've upgraded to write lock access without re-checking!
		AtomicValue -= 1;
		return true;
	}

protected:

	// We need to do an atomic operation to know there are multiple writers, this is why we reserve more than one bit for them.
	// See `UE::Private::FMTAccessDetectorRaceReportScope` for how both faulty callstacks are captured.
	static constexpr uint32 WriterBits = 0xfff00000;
	static constexpr uint32 WriterIncrementValue = 0x100000;

	mutable std::atomic<uint32> AtomicValue;
};

/**
 * Same as FRWAccessDetector, but support re-entrance on the write access
 * See FRWFullyRecursiveAccessDetector for read access re-entrance when holding a write access
 */
struct FRWRecursiveAccessDetector : public FRWAccessDetector
{
public:
	/**
	 * Acquires write access, will check if there are readers or other writers
	 * @return true if no errors were detected
	 */
	inline bool AcquireWriteAccess() const
	{
		uint32 CurThreadID = FPlatformTLS::GetCurrentThreadId();

		if (WriterThreadID == CurThreadID)
		{
			RecursiveDepth++;
			return true;
		}
		else if (FRWAccessDetector::AcquireWriteAccess())
		{
			check(RecursiveDepth == 0);
			WriterThreadID = CurThreadID;
			RecursiveDepth++;
			return true;
		}
		return false;
	}

	/**
	 * Releases write access, will check if there are readers or other writers
	 * @return true if no errors were detected
	 */
	inline bool ReleaseWriteAccess() const
	{
		uint32 CurThreadID = FPlatformTLS::GetCurrentThreadId();
		if (WriterThreadID == CurThreadID)
		{
			check(RecursiveDepth > 0);
			RecursiveDepth--;

			if (RecursiveDepth != 0)
			{
				return true;
			}
			WriterThreadID = (uint32)-1;
		}
		// else, this can happen when a user continues pass a reported error, 
		// just trying to keep things going as best as possible.

		// a single call for this function to be small enough to be inlined
		return FRWAccessDetector::ReleaseWriteAccess();
	}

protected:
	mutable uint32 WriterThreadID = (uint32)-1;
	mutable int32 RecursiveDepth = 0;
};

/**
 * Same as FRWRecursiveAccessDetector, but support re-entrance on read access when holding a write access.
 */
struct FRWFullyRecursiveAccessDetector : public FRWRecursiveAccessDetector
{
public:
	/**
	 * Acquires read access, will check if there are any writers
	 * @return true if no errors were detected
	 */
	inline bool AcquireReadAccess() const
	{
		uint32 CurThreadID = FPlatformTLS::GetCurrentThreadId();
		if (WriterThreadID == CurThreadID)
		{
			return true;
		}
		return FRWAccessDetector::AcquireReadAccess();
	}

	/**
	 * Releases read access, will check if there are any writers
	 * @return true if no errors were detected
	 */
	inline bool ReleaseReadAccess() const
	{
		uint32 CurThreadID = FPlatformTLS::GetCurrentThreadId();
		if (WriterThreadID == CurThreadID)
		{
			return true;
		}
		return FRWAccessDetector::ReleaseReadAccess();
	}
};

struct FBaseScopedAccessDetector
{
};

template<typename RWAccessDetector>
struct TScopedReaderAccessDetector : public FBaseScopedAccessDetector
{
public:

	inline TScopedReaderAccessDetector(RWAccessDetector& InAccessDetector)
	: AccessDetector(InAccessDetector)
	{
		AccessDetector.AcquireReadAccess();
	}

	UE_FORCEINLINE_HINT ~TScopedReaderAccessDetector()
	{
		AccessDetector.ReleaseReadAccess();
	}
private:
	RWAccessDetector& AccessDetector;
};

template<typename RWAccessDetector>
UE_FORCEINLINE_HINT TScopedReaderAccessDetector<RWAccessDetector> MakeScopedReaderAccessDetector(RWAccessDetector& InAccessDetector)
{
	return TScopedReaderAccessDetector<RWAccessDetector>(InAccessDetector);
}

template<typename RWAccessDetector>
struct TScopedWriterDetector : public FBaseScopedAccessDetector
{
public:
	inline TScopedWriterDetector(RWAccessDetector& InAccessDetector)
		: AccessDetector(InAccessDetector)
	{
		AccessDetector.AcquireWriteAccess();
	}

	UE_FORCEINLINE_HINT ~TScopedWriterDetector()
	{
		AccessDetector.ReleaseWriteAccess();
	}
private:
	RWAccessDetector& AccessDetector;
};

template<typename RWAccessDetector>
UE_FORCEINLINE_HINT TScopedWriterDetector<RWAccessDetector> MakeScopedWriterAccessDetector(RWAccessDetector& InAccessDetector)
{
	return TScopedWriterDetector<RWAccessDetector>(InAccessDetector);
}

/** 
 * race detector supporting multiple readers (MR) single writer (SW) recursive access, a write from inside a read, a read from inside a write 
 * and all other combinations. is zero initializable. supports destruction while being "accessed"
 */
class FMRSWRecursiveAccessDetector
{
	friend class UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests;

private:
	// despite 0 is a valid TID on some platforms, we store actual TID + 1 to avoid collisions. it's required to use 0 as 
	// an invalid TID for zero-initilization
	static constexpr uint32 InvalidThreadId = 0;

	union FState
	{
		uint64 Value;

		struct
		{
			uint32 ReaderNum : 20;
			uint32 WriterNum : 12;
			uint32 WriterThreadId;
		};

		constexpr FState()
			: Value(0)
		{
			static_assert(sizeof(FState) == sizeof(uint64)); // `FState` is stored in `std::atomic<uint64>`
		}

		explicit constexpr FState(uint64 InValue)
			: Value(InValue)
		{
		}

		constexpr FState(uint32 InReaderNum, uint32 InWriterNum, uint32 InWriterThreadId)
			: ReaderNum(InReaderNum)
			, WriterNum(InWriterNum)
			, WriterThreadId(InWriterThreadId)
		{
		}

		uint32 GetWriterThreadId() const
		{
			return WriterThreadId - 1;
		}

		void SetWriterThreadId(uint32 ThreadId)
		{
			WriterThreadId = ThreadId + 1; // to shift from 0 TID that is considered "invalid"
		}
	};

	// atomic ops are relaxed to preserve the original memory order, as the detector is compiled out in non-dev builds. The exceptions
	// are the ones that keep a thread at its racing access while it is reported, see `ReleaseReadAccess`
	mutable std::atomic<uint64> State{ 0 }; // it's actually FState, but we need to do `atomic::fetch_add` on it

	UE_FORCEINLINE_HINT FState LoadState() const
	{
		return FState(State.load(std::memory_order_relaxed));
	}

	UE_FORCEINLINE_HINT static FState AddWriter(FState InState, uint32 ThreadId)
	{
		return FState{ InState.ReaderNum, InState.WriterNum + 1u, ThreadId + 1 };
	}

	UE_FORCEINLINE_HINT static FState RemoveWriter(FState InState)
	{
		return FState{ InState.ReaderNum, InState.WriterNum - 1u, InState.WriterNum != 1 ? InState.WriterThreadId : InvalidThreadId };
	}

	inline FState IncrementReaderNum() const
	{
		constexpr FState OneReader{ 1, 0, 0 };
		return FState(State.fetch_add(OneReader.Value, std::memory_order_relaxed));
	}

	inline FState DecrementReaderNum() const
	{
		constexpr FState OneReader{ 1, 0, 0 };
		// ordered with the check for a race report that follows, see `ReleaseReadAccess`
		return FState(State.fetch_sub(OneReader.Value, std::memory_order_seq_cst));
	}

	UE_FORCEINLINE_HINT static bool HasOtherThreadWriter(FState InState)
	{
		return InState.WriterNum != 0 && InState.GetWriterThreadId() != FPlatformTLS::GetCurrentThreadId();
	}

	struct FWriterRaceCallstacks;

	// Reports the race of a read access acquired on the current thread with a write access on another thread, unless that write access
	// was released in the meantime: its thread has then reported the race, see `ReleaseWriteAccessSlow`.
	// See `UE::Private::FMTAccessDetectorRaceReportScope`.
	UE_COLD void ReportOtherThreadWriter() const
	{
		UE::Private::FMTAccessDetectorRaceReportScope RaceReportScope;

		FState LocalState = LoadState();
		if (HasOtherThreadWriter(LocalState))
		{
			uint32 CurrentThreadId = FPlatformTLS::GetCurrentThreadId();
			FWriterRaceCallstacks Callstacks{ *this, LocalState.GetWriterThreadId(), LocalState.WriterNum };
			ensureMsgf(UE::Private::FMTAccessDetectorOptions::SuppressCheckFailure(),
				TEXT("Data race detected! Acquiring read access on thread %u concurrently with %d writers on thread %u:\nCurrent thread %u callstack:\n%s\nWriter thread %u callstack:\n%s"),
				CurrentThreadId, LocalState.WriterNum, LocalState.GetWriterThreadId(),
				CurrentThreadId, *Callstacks.GetCurrentThread(),
				LocalState.GetWriterThreadId(), *Callstacks.GetWriterThread());
		}
	}

	// copying is reading
	UE_FORCEINLINE_HINT void CheckCopied() const
	{
		if (UNLIKELY(LoadState().WriterNum != 0))
		{
			AcquireReadAccess();
			ReleaseReadAccess();
		}
	}

	static FString GetCurrentThreadCallstack()
	{
		const SIZE_T StackTraceSize = 65536;
		ANSICHAR StackTrace[StackTraceSize] = { 0 };
		FPlatformStackWalk::StackWalkAndDump(StackTrace, StackTraceSize, 0); 
		return ANSI_TO_TCHAR(StackTrace);
	}

	static FString GetThreadCallstack(uint32 ThreadId)
	{
		if (ThreadId == uint32(-1))
		{
			return TEXT("[none]");
		}

		// to get the callstack of another thread we suspend it first. it's a bad idea to suspend the current thread
		if (FPlatformTLS::GetCurrentThreadId() == ThreadId)
		{
			return GetCurrentThreadCallstack();
		}

		const SIZE_T StackTraceSize = 65536;
		ANSICHAR StackTrace[StackTraceSize] = { 0 };
		FPlatformStackWalk::ThreadStackWalkAndDump(StackTrace, StackTraceSize, 0, ThreadId); 
		return ANSI_TO_TCHAR(StackTrace);
	}

	// The callstacks to report for a race with a writer on another thread, captured when the report needs them.
	// The writer thread waits for the report for a limited time, see `UE::Private::FMTAccessDetectorRaceReportScope`. Its callstack
	// is captured first, and without the symbols as they can be long to get. It is reported as gone if the writer has released its
	// access by then, as the callstack doesn't show the race anymore.
	struct FWriterRaceCallstacks
	{
		const FMRSWRecursiveAccessDetector& Detector;
		uint32 WriterThreadId;
		// the number of writers that the detector still has if the writer thread hasn't released its access
		uint32 MinWriterNum;

		bool bCaptured = false;
		FString CurrentThread;
		FString WriterThread;

		const FString& GetCurrentThread()
		{
			Capture();
			return CurrentThread;
		}

		const FString& GetWriterThread()
		{
			Capture();
			return WriterThread;
		}

		bool HasWriterReleasedAccess() const
		{
			return Detector.LoadState().WriterNum < MinWriterNum;
		}

		void Capture()
		{
			if (bCaptured)
			{
				return;
			}
			bCaptured = true;

			const TCHAR* GoneWriterThread = TEXT("[gone: the writer has released its access before its callstack was captured]");

			constexpr uint32 MaxDepth = 100;
			uint64 BackTrace[MaxDepth];
			uint32 Depth = 0;

			const bool bOtherThread = WriterThreadId != uint32(-1) && WriterThreadId != FPlatformTLS::GetCurrentThreadId();
			if (bOtherThread)
			{
				Depth = FPlatformStackWalk::CaptureThreadStackBackTrace(WriterThreadId, BackTrace, MaxDepth);
			}
			const bool bWriterGone = HasWriterReleasedAccess();

			CurrentThread = GetCurrentThreadCallstack();

			if (!bOtherThread)
			{
				WriterThread = GetThreadCallstack(WriterThreadId);
			}
			else if (bWriterGone)
			{
				WriterThread = GoneWriterThread;
			}
			else if (Depth == 0)
			{
				// the platform can't capture the callstack of another thread without its symbols
				WriterThread = GetThreadCallstack(WriterThreadId);
				if (HasWriterReleasedAccess())
				{
					WriterThread = GoneWriterThread;
				}
			}
			else
			{
				for (uint32 Index = 0; Index != Depth; ++Index)
				{
					ANSICHAR HumanReadableString[1024] = { 0 };
					FPlatformStackWalk::ProgramCounterToHumanReadableString(Index, BackTrace[Index], HumanReadableString, UE_ARRAY_COUNT(HumanReadableString));
					WriterThread += ANSI_TO_TCHAR(HumanReadableString);
					WriterThread += LINE_TERMINATOR;
				}
			}
		}
	};

//////////////////////////////////////////////////////////////////////
// DestructionSentinel
// This access detector supports its destruction (along with its owner) while being "accessed". If this is expected, acquire/release access 
// overloads must be used with a destruction sentinel stored on the callstack. If destroyed, `~FMRSWRecursiveAccessDetector()` will 
// clean up after the destroyed instance and notify the user (`FDestructionSentinel::bDestroyed`) that the release method can't be called as 
// the instance was destroyed.
public:
	enum class EAccessType { Reader, Writer };

	struct FDestructionSentinel
	{
		UE_FORCEINLINE_HINT explicit FDestructionSentinel(EAccessType InAccessType)
			: AccessType(InAccessType)
		{
		}

		EAccessType AccessType;
		const FMRSWRecursiveAccessDetector* Accessor;
		bool bDestroyed = false;
	};

private:
	// a TLS stack of destruction sentinels shared by all access detector instances on the callstack. the same access detector instance can have
	// multiple destruction sentinels on the stack. the next "release access" with destruction sentinel always matches the top of the stack
	using FDestructionSentinelStackTls = TArray<FDestructionSentinel*, TInlineAllocator<4>>;
	
	static CORE_API FDestructionSentinelStackTls& GetDestructionSentinelStackTls();
//////////////////////////////////////////////////////////////////////

private:
	///////////////////////////////////////////////
	// to support a write access from inside a read access on the same thread, we need to know that there're no readers on other threads.
	// As we can't have TLS slot per access detector instance, a single one is shared between multiple instances with the assumption that
	// there rarely will be more than one reader registered.
	struct FReaderNum
	{
		const FMRSWRecursiveAccessDetector* Reader;
		uint32 Num;
	};

	using FReadersTls = TArray<FReaderNum, TInlineAllocator<4>>;
	
	static CORE_API FReadersTls& GetReadersTls();

	void RemoveReaderFromTls() const
	{
		FReadersTls& ReadersTls = GetReadersTls();

		int32 ReaderIndex = ReadersTls.IndexOfByPredicate([this](FReaderNum ReaderNum) { return ReaderNum.Reader == this; });

		ensureMsgf(ReaderIndex != INDEX_NONE,
			TEXT("Either invalid usage of the access detector (no matching AcquireReadAccess()) or the access detector was trivially relocated (this instance is not registered): %u readers, %u writers on thread %u:\nCurrent thread %u callstack:\n%s"),
			LoadState().ReaderNum, LoadState().WriterNum, LoadState().GetWriterThreadId(), 
			FPlatformTLS::GetCurrentThreadId(), *GetCurrentThreadCallstack());

		if (ReaderIndex == INDEX_NONE)
		{
			return; // to avoid asserting on the next line inside TArray
		}

		uint32 ReaderNum = --ReadersTls[ReaderIndex].Num;
		if (ReaderNum == 0)
		{
			ReadersTls.RemoveAtSwap(ReaderIndex, EAllowShrinking::No);
		}
	}

	uint32 GetCurrentThreadReaderNum() const
	{
		const FReadersTls& ReadersTls = GetReadersTls();

		int32 ReaderIndex = ReadersTls.IndexOfByPredicate([this](FReaderNum ReaderNum) { return ReaderNum.Reader == this; });

		return ReaderIndex != INDEX_NONE ? ReadersTls[ReaderIndex].Num : 0;
	}
	///////////////////////////////////////////////

public:
	FMRSWRecursiveAccessDetector() = default;

	UE_FORCEINLINE_HINT FMRSWRecursiveAccessDetector(const FMRSWRecursiveAccessDetector& Other)
		// just default initialization, the copy is not being accessed
	{
		Other.CheckCopied();
	}

	inline FMRSWRecursiveAccessDetector& operator=(const FMRSWRecursiveAccessDetector& Other)
		// do not alter the state, it can be accessed
	{
		Other.CheckCopied();
		return *this;
	}

	// use copy construction/assignment ^^ for move semantics too

	inline ~FMRSWRecursiveAccessDetector()
	{
		// search for all destruction sentinels for this instance and remove them from the stack, while building an expected correct state of
		// the access detector.
		FState ExpectedState;
		for (int DestructionSentinelIndex = 0; DestructionSentinelIndex != GetDestructionSentinelStackTls().Num(); ++DestructionSentinelIndex)
		{
			FDestructionSentinel& DestructionSentinel = *GetDestructionSentinelStackTls()[DestructionSentinelIndex];
			if (DestructionSentinel.Accessor == this)
			{
				DestructionSentinel.bDestroyed = true;
				if (DestructionSentinel.AccessType == EAccessType::Reader)
				{
					++ExpectedState.ReaderNum;

					RemoveReaderFromTls();
				}
				else
				{
					++ExpectedState.WriterNum;
					ExpectedState.SetWriterThreadId(FPlatformTLS::GetCurrentThreadId());
				}

				GetDestructionSentinelStackTls().RemoveAt(DestructionSentinelIndex, EAllowShrinking::No);
				--DestructionSentinelIndex;
			}
		}

		if (LoadState().Value != ExpectedState.Value)
		{
			UE::Private::FMTAccessDetectorRaceReportScope RaceReportScope;
			FWriterRaceCallstacks Callstacks{ *this, LoadState().GetWriterThreadId(), LoadState().WriterNum };
			ensureMsgf(UE::Private::FMTAccessDetectorOptions::SuppressCheckFailure(),
				TEXT("Race detector destroyed while being accessed on another thread: %d readers, %d writers on thread %u:\nCurrent thread %u callstack:\n%s\nWriter thread %u callstack:\n%s"),
				LoadState().ReaderNum - ExpectedState.ReaderNum, 
				LoadState().WriterNum - ExpectedState.WriterNum, LoadState().GetWriterThreadId(), 
				FPlatformTLS::GetCurrentThreadId(), *Callstacks.GetCurrentThread(),
				LoadState().GetWriterThreadId(), *Callstacks.GetWriterThread());
		}
	}

	inline bool AcquireReadAccess() const
	{
		FState PrevState = IncrementReaderNum();

		bool bSuccess = true;
		if (UNLIKELY(HasOtherThreadWriter(PrevState)))
		{
			ReportOtherThreadWriter();
			bSuccess = false;
		}

		FReadersTls& ReadersTls = GetReadersTls();

		// register the reader in TLS
		int32 ReaderIndex = PrevState.ReaderNum == 0 ? 
			INDEX_NONE : 
			ReadersTls.IndexOfByPredicate([this](FReaderNum ReaderNum) { return ReaderNum.Reader == this; });
		if (ReaderIndex == INDEX_NONE)
		{
			ReadersTls.Add(FReaderNum{this, 1});
		}
		else
		{
			++ReadersTls[ReaderIndex].Num;
		}

		return bSuccess;
	}

	// an overload that handles access detector destruction from inside a read access, must be used along with the corresponding
	// overload of `ReleaseReadAccess`
	inline bool AcquireReadAccess(FDestructionSentinel& DestructionSentinel) const
	{
		DestructionSentinel.Accessor = this;
		GetDestructionSentinelStackTls().Add(&DestructionSentinel);

		return AcquireReadAccess();
	}

	inline bool ReleaseReadAccess() const
	{
		RemoveReaderFromTls();
		DecrementReaderNum();

		// no need to check for writers, unless a race is being reported: a writer on another thread has acquired its access from inside
		// its race report, see `AcquireWriteAccessSlow`, and this reader can't leave before the report is done.
		// the state is contended by the readers and isn't read otherwise. the decrement, this check and what the reporting writer does
		// to the state are sequentially consistent: on weakly ordered CPUs, this reader could miss the report that sees it otherwise
		if (UNLIKELY(UE::Private::FMTAccessDetectorRaceReportScope::IsRaceReported()) && HasOtherThreadWriter(LoadState()))
		{
			UE::Private::FMTAccessDetectorRaceReportScope RaceReportScope;
			return false;
		}

		return true;
	}

	// an overload that handles access detector destruction from inside a read access, must be used along with the corresponding
	// overload of `AcquireReadAccess`
	inline bool ReleaseReadAccess(FDestructionSentinel& DestructionSentinel) const
	{
		bool bSuccess = ReleaseReadAccess();

		checkSlow(DestructionSentinel.Accessor == this);
		checkfSlow(GetDestructionSentinelStackTls().Num() != 0, TEXT("An attempt to remove a not registered destruction sentinel"));
		checkfSlow(GetDestructionSentinelStackTls().Last() == &DestructionSentinel, TEXT("Mismatched destruction sentinel: %p != %p"), GetDestructionSentinelStackTls().Last(), &DestructionSentinel);

		GetDestructionSentinelStackTls().RemoveAtSwap(GetDestructionSentinelStackTls().Num() - 1);

		return bSuccess;
	}

private:
	// acquires write access when there are readers or writers already
	UE_COLD bool AcquireWriteAccessSlow(uint32 CurrentThreadId)
	{
		// all readers must be on the current thread
		const uint32 CurrentThreadReaderNum = GetCurrentThreadReaderNum();

		FState LocalState = LoadState();
		while (LocalState.ReaderNum == CurrentThreadReaderNum && (LocalState.WriterNum == 0 || LocalState.GetWriterThreadId() == CurrentThreadId))
		{
			if (State.compare_exchange_weak(LocalState.Value, AddWriter(LocalState, CurrentThreadId).Value, std::memory_order_relaxed))
			{
				return true;
			}
		}

		// A race. The write access is acquired from inside the race report, and after the racing accesses for sure: these can't be
		// released before the report is done, as their threads wait for it when they see this write access.
		// See `UE::Private::FMTAccessDetectorRaceReportScope`.
		UE::Private::FMTAccessDetectorRaceReportScope RaceReportScope;

		LocalState = LoadState();
		FState NewState;
		do
		{
			// with writers on several threads, none of them is the writer thread: any access races with them until they are all released
			const bool bOtherThreadWriter = LocalState.WriterNum != 0 && LocalState.GetWriterThreadId() != CurrentThreadId;
			NewState = FState{ LocalState.ReaderNum, LocalState.WriterNum + 1u, bOtherThreadWriter ? InvalidThreadId : CurrentThreadId + 1 };
		}
		while (!State.compare_exchange_weak(LocalState.Value, NewState.Value, std::memory_order_seq_cst)); // see `ReleaseReadAccess`

		bool bSuccess = true;

		if (LocalState.ReaderNum != CurrentThreadReaderNum)
		{
			// without any reader on the current thread, the detector can also have been trivially relocated: its readers are registered by address
			ensureMsgf(UE::Private::FMTAccessDetectorOptions::SuppressCheckFailure(),
				TEXT("%s: %u reader(s) on another thread(s) while acquiring write access.\nCurrent thread %u callstack:\n%s"),
				CurrentThreadReaderNum == 0 ? TEXT("Either a data race detected or the access detector was trivially relocated") : TEXT("Data race detected"),
				LocalState.ReaderNum - CurrentThreadReaderNum, CurrentThreadId, *GetCurrentThreadCallstack());

			bSuccess = false;
		}

		if (LocalState.WriterNum != 0 && LocalState.GetWriterThreadId() != CurrentThreadId)
		{
			FWriterRaceCallstacks Callstacks{ *this, LocalState.GetWriterThreadId(), LocalState.WriterNum + 1u };
			ensureMsgf(UE::Private::FMTAccessDetectorOptions::SuppressCheckFailure(),
				TEXT("Data race detected: acquiring write access on thread %u concurrently with %d writers on thread %u:\nCurrent thread %u callstack:\n%s\nWriter thread %u callstack:\n%s"),
				CurrentThreadId, LocalState.WriterNum, LocalState.GetWriterThreadId(),
				CurrentThreadId, *Callstacks.GetCurrentThread(),
				LocalState.GetWriterThreadId(), *Callstacks.GetWriterThread());

			bSuccess = false;
		}

		return bSuccess;
	}

	// releases write access when there are readers or other writers
	UE_COLD bool ReleaseWriteAccessSlow()
	{
		// all readers must be on the current thread, and a writer that has acquired its access after this one too
		const uint32 CurrentThreadReaderNum = GetCurrentThreadReaderNum();
		const uint32 CurrentThreadId = FPlatformTLS::GetCurrentThreadId();

		FState LocalState = LoadState();
		while (LocalState.ReaderNum == CurrentThreadReaderNum && (LocalState.WriterNum <= 1 || LocalState.GetWriterThreadId() == CurrentThreadId))
		{
			if (State.compare_exchange_weak(LocalState.Value, RemoveWriter(LocalState).Value, std::memory_order_relaxed))
			{
				return true;
			}
		}

		// A race. Readers on other threads are reported while this write access is still acquired: they can't be released before the
		// report is done, as their threads wait for it when they see this write access. A writer on another thread has acquired its
		// access from inside its race report, see `AcquireWriteAccessSlow`, and this writer can't leave before that report is done.
		// See `UE::Private::FMTAccessDetectorRaceReportScope`.
		UE::Private::FMTAccessDetectorRaceReportScope RaceReportScope;

		// sequentially consistent, as the compare-exchange below: the readers seen here wait for this report, see `ReleaseReadAccess`
		LocalState = FState(State.load(std::memory_order_seq_cst));
		do
		{
			if (LocalState.ReaderNum != CurrentThreadReaderNum)
			{
				ensureMsgf(UE::Private::FMTAccessDetectorOptions::SuppressCheckFailure(),
					TEXT("Data race detected: %d reader(s) on another thread(s) while releasing write access.\nCurrent thread %u callstack:\n%s"),
					LocalState.ReaderNum - CurrentThreadReaderNum, CurrentThreadId, *GetCurrentThreadCallstack());
			}
		}
		while (!State.compare_exchange_weak(LocalState.Value, RemoveWriter(LocalState).Value, std::memory_order_seq_cst));

		return false;
	}

public:
	inline bool AcquireWriteAccess()
	{
		uint32 CurrentThreadId = FPlatformTLS::GetCurrentThreadId();

		FState LocalState = LoadState();
		do
		{
			if (UNLIKELY(LocalState.ReaderNum != 0 || (LocalState.WriterNum != 0 && LocalState.GetWriterThreadId() != CurrentThreadId)))
			{
				return AcquireWriteAccessSlow(CurrentThreadId);
			}
		}
		while (UNLIKELY(!State.compare_exchange_weak(LocalState.Value, AddWriter(LocalState, CurrentThreadId).Value, std::memory_order_relaxed)));

		return true;
	}

	// an overload that handles access detector destruction from inside a write access, must be used along with the corresponding
	// overload of `ReleaseWriteAccess`
	inline bool AcquireWriteAccess(FDestructionSentinel& DestructionSentinel)
	{
		DestructionSentinel.Accessor = this;
		GetDestructionSentinelStackTls().Add(&DestructionSentinel);

		return AcquireWriteAccess();
	}

	inline bool ReleaseWriteAccess()
	{
		FState LocalState = LoadState();
		do
		{
			if (UNLIKELY(LocalState.ReaderNum != 0 || LocalState.WriterNum != 1))
			{
				return ReleaseWriteAccessSlow();
			}
		}
		while (UNLIKELY(!State.compare_exchange_weak(LocalState.Value, RemoveWriter(LocalState).Value, std::memory_order_relaxed)));

		return true;
	}

	// an overload that handles access detector destruction from inside a write access, must be used along with the corresponding
	// overload of `AcquireWriteAccess`
	inline bool ReleaseWriteAccess(FDestructionSentinel& DestructionSentinel)
	{
		bool bSuccess = ReleaseWriteAccess();

		FDestructionSentinelStackTls& DestructionSentinelStackTls = GetDestructionSentinelStackTls();
		checkSlow(DestructionSentinel.Accessor == this);
		checkfSlow(GetDestructionSentinelStackTls().Num() != 0, TEXT("An attempt to remove a not registered destruction sentinel"));
		checkfSlow(GetDestructionSentinelStackTls().Last() == &DestructionSentinel, TEXT("Mismatched destruction sentinel: %p != %p"), GetDestructionSentinelStackTls().Last(), &DestructionSentinel);

		GetDestructionSentinelStackTls().RemoveAtSwap(GetDestructionSentinelStackTls().Num() - 1);

		return bSuccess;
	}
};

///////////////////////////////////////////////////////////////////

#define UE_MT_DECLARE_RW_ACCESS_DETECTOR(AccessDetector) FRWAccessDetector AccessDetector
#define UE_MT_DECLARE_RW_RECURSIVE_ACCESS_DETECTOR(AccessDetector) FRWRecursiveAccessDetector AccessDetector
#define UE_MT_DECLARE_RW_FULLY_RECURSIVE_ACCESS_DETECTOR(AccessDetector) FRWFullyRecursiveAccessDetector AccessDetector
#define UE_MT_DECLARE_MRSW_RECURSIVE_ACCESS_DETECTOR(AccessDetector) FMRSWRecursiveAccessDetector AccessDetector

#define UE_MT_SCOPED_READ_ACCESS(AccessDetector) const FBaseScopedAccessDetector& UE_JOIN(ScopedMTAccessDetector_,__LINE__) = MakeScopedReaderAccessDetector(AccessDetector)
#define UE_MT_SCOPED_WRITE_ACCESS(AccessDetector) const FBaseScopedAccessDetector& UE_JOIN(ScopedMTAccessDetector_,__LINE__) = MakeScopedWriterAccessDetector(AccessDetector)

#define UE_MT_ACQUIRE_READ_ACCESS(AccessDetector) (AccessDetector).AcquireReadAccess()
#define UE_MT_RELEASE_READ_ACCESS(AccessDetector) (AccessDetector).ReleaseReadAccess()
#define UE_MT_ACQUIRE_WRITE_ACCESS(AccessDetector) (AccessDetector).AcquireWriteAccess()
#define UE_MT_RELEASE_WRITE_ACCESS(AccessDetector) (AccessDetector).ReleaseWriteAccess()

#else // ENABLE_MT_DETECTOR

#define UE_MT_DECLARE_RW_ACCESS_DETECTOR(AccessDetector)
#define UE_MT_DECLARE_RW_RECURSIVE_ACCESS_DETECTOR(AccessDetector)
#define UE_MT_DECLARE_RW_FULLY_RECURSIVE_ACCESS_DETECTOR(AccessDetector)
#define UE_MT_DECLARE_MRSW_RECURSIVE_ACCESS_DETECTOR(AccessDetector)

#define UE_MT_SCOPED_READ_ACCESS(AccessDetector) 
#define UE_MT_SCOPED_WRITE_ACCESS(AccessDetector)

#define UE_MT_ACQUIRE_READ_ACCESS(AccessDetector)
#define UE_MT_RELEASE_READ_ACCESS(AccessDetector)
#define UE_MT_ACQUIRE_WRITE_ACCESS(AccessDetector)
#define UE_MT_RELEASE_WRITE_ACCESS(AccessDetector)

#endif // ENABLE_MT_DETECTOR
