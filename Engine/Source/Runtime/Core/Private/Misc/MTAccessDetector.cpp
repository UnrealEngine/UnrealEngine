// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/MTAccessDetector.h"
#include "Async/ParkingLot.h"
#include "AutoRTFM.h"
#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "Misc/MonotonicTime.h"
#include "Templates/Function.h"

#if ENABLE_MT_DETECTOR

CORE_API bool UE::Private::FMTAccessDetectorOptions::bSuppressCheckFailure = false;

namespace UE::Private
{
#if WITH_DEV_AUTOMATION_TESTS
	// called with each race report whose check failure is suppressed
	static TFunction<void()> SuppressedCheckFailureCallback;
#endif

	bool FMTAccessDetectorOptions::SuppressCheckFailure()
	{
#if WITH_DEV_AUTOMATION_TESTS
		if (bSuppressCheckFailure && SuppressedCheckFailureCallback)
		{
			SuppressedCheckFailureCallback();
		}
#endif
		return bSuppressCheckFailure;
	}

	static float GMaxRaceReportWaitTime = 1.0f;
	static FAutoConsoleVariableRef CVarMaxRaceReportWaitTime(
		TEXT("core.MTAccessDetector.MaxRaceReportWaitTime"),
		GMaxRaceReportWaitTime,
		TEXT("Max time in seconds that a thread waits for the report that another thread makes of a race detected by an access detector, when it's made by an ensure. ")
		TEXT("The thread waits to still be at its racing access when its callstack is captured. Negative for no limit, at the risk of a deadlock if the report needs what the waiting thread owns."),
		ECVF_Default);

	std::atomic<uint32> FMTAccessDetectorRaceReportScope::ReportingThreadId{ 0 };
	// reporting a race can run into another one. only accessed by the reporting thread: `ReportingThreadId` is released and acquired
	// with memory orders that make the next reporting thread see what the previous one has written
	static uint32 RaceReportDepth = 0;
	// the checks that are being fired to report a race
	static std::atomic<int32> NumRaceReportChecks{ 0 };

	FMTAccessDetectorRaceReportScope::FMTAccessDetectorRaceReportScope()
	{
		const uint32 ThreadId = FPlatformTLS::GetCurrentThreadId() + 1;
		if (ReportingThreadId.load(std::memory_order_relaxed) == ThreadId)
		{
			++RaceReportDepth;
			bExclusive = true;
			return;
		}

		const FMonotonicTimePoint MaxWaitTime = FMonotonicTimePoint::Now() + FMonotonicTimeSpan::FromSeconds(GMaxRaceReportWaitTime);
		for (;;)
		{
			uint32 NoThreadId = 0;
			// sequentially consistent for `IsRaceReported`
			if (ReportingThreadId.compare_exchange_strong(NoThreadId, ThreadId, std::memory_order_seq_cst, std::memory_order_relaxed))
			{
				RaceReportDepth = 1;
				bExclusive = true;
				return;
			}

			auto IsRaceReported = [] { return ReportingThreadId.load(std::memory_order_relaxed) != 0; };

			// a check is fatal, or stops in a debugger: this thread must be there
			if (GMaxRaceReportWaitTime < 0.0f || NumRaceReportChecks.load(std::memory_order_relaxed) != 0 || GIsCriticalError)
			{
				UE::ParkingLot::Wait(&ReportingThreadId, IsRaceReported, nullptr);
			}
			else if (FMonotonicTimePoint::Now() < MaxWaitTime)
			{
				UE::ParkingLot::WaitUntil(&ReportingThreadId, IsRaceReported, nullptr, MaxWaitTime);
			}
			else
			{
				return;
			}
		}
	}

	FMTAccessDetectorRaceReportScope::~FMTAccessDetectorRaceReportScope()
	{
		if (bExclusive && --RaceReportDepth == 0)
		{
			ReportingThreadId.store(0, std::memory_order_release);
			UE::ParkingLot::WakeAll(&ReportingThreadId);
		}
	}

	void FMTAccessDetectorRaceReportScope::ReportRace(const TCHAR* Message) const
	{
		++NumRaceReportChecks;
		checkf(FMTAccessDetectorOptions::SuppressCheckFailure(), TEXT("%s"), Message);
		--NumRaceReportChecks;
	}
}

FMRSWRecursiveAccessDetector::FReadersTls& FMRSWRecursiveAccessDetector::GetReadersTls()
{
	thread_local FReadersTls ReadersTls;
	return ReadersTls;
}

FMRSWRecursiveAccessDetector::FDestructionSentinelStackTls& FMRSWRecursiveAccessDetector::GetDestructionSentinelStackTls()
{
	thread_local FDestructionSentinelStackTls DestructionSentinelStackTls;
	return DestructionSentinelStackTls;
}

#endif

#if ENABLE_MT_DETECTOR && WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "HAL/Thread.h"
#include "GenericPlatform/GenericPlatformProcess.h"
#include "Tasks/Task.h"
#include "Tests/Benchmark.h"

//----------------------------------------------------------------------//
class UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests
{
public:
	/** @param InCallback	called with each suppressed check failure, from the thread that reports the race */
	explicit FMTAccessDetectorSuppressCheckFailuresForUnitTests(TFunction<void()> InCallback = nullptr)
		: bOriginalValue(UE::Private::FMTAccessDetectorOptions::bSuppressCheckFailure)
	{
		// the callback is called from race reports
		UE::Private::FMTAccessDetectorRaceReportScope RaceReportScope;
		OriginalCallback = MoveTemp(UE::Private::SuppressedCheckFailureCallback);
		UE::Private::SuppressedCheckFailureCallback = MoveTemp(InCallback);
		UE::Private::FMTAccessDetectorOptions::bSuppressCheckFailure = true;
	}

	~FMTAccessDetectorSuppressCheckFailuresForUnitTests()
	{
		UE::Private::FMTAccessDetectorRaceReportScope RaceReportScope;
		UE::Private::FMTAccessDetectorOptions::bSuppressCheckFailure = bOriginalValue;
		UE::Private::SuppressedCheckFailureCallback = MoveTemp(OriginalCallback);
	}

	/** @return what a race report says of the callstack of the thread that has `NumWriters` write accesses on the detector */
	static FString GetWriterThreadCallstack(const FMRSWRecursiveAccessDetector& Detector, uint32 NumWriters)
	{
		FMRSWRecursiveAccessDetector::FWriterRaceCallstacks Callstacks{ Detector, Detector.LoadState().GetWriterThreadId(), NumWriters };
		return Callstacks.GetWriterThread();
	}

private:
	bool bOriginalValue = false;
	TFunction<void()> OriginalCallback;
};

//----------------------------------------------------------------------//
// FRWAccessDetector tests
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRWAccessDetector_ConcurentReadTest, "System.Core.Misc.MTAccessDetector.ConcurrentReadAccess", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FRWAccessDetector_ConcurentReadTest::RunTest(const FString& Parameters)
{
	bool bReading1 = false;
	bool bReading2 = false;
	UE_MT_DECLARE_RW_ACCESS_DETECTOR(MTAccessDetector);

	bool bSuccess = true;
	FThread AccessThread = FThread(TEXT("AccessThread"), [&]()
	{
		bSuccess &= TestTrue(TEXT("Acquiring Read Access 1"), MTAccessDetector.AcquireReadAccess());
		bReading1 = true;
		while (!bReading2) { FPlatformProcess::SleepNoStats(0.01f); }
		bSuccess &= TestTrue(TEXT("Releasing Read Access 1"), MTAccessDetector.ReleaseReadAccess());
		return true;
	});
	while (!bReading1) { FPlatformProcess::SleepNoStats(0.01f); }
	bSuccess &= TestTrue(TEXT("Acquiring Read Access 2"), MTAccessDetector.AcquireReadAccess());
	bReading2 = true;
	AccessThread.Join();
	bSuccess &= TestTrue(TEXT("Releasing Read Access 2"), MTAccessDetector.ReleaseReadAccess());

	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRWAccessDetector_ConcurentWriteTest, "System.Core.Misc.MTAccessDetector.ConcurrentWriteAccess", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FRWAccessDetector_ConcurentWriteTest::RunTest(const FString& Parameters)
{
	UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests SuppressCheckFailures;

	bool bWriting1 = false;
	bool bWriting2 = false;
	UE_MT_DECLARE_RW_ACCESS_DETECTOR(MTAccessDetector);

	bool bSuccess = true;
	FThread AccessThread = FThread(TEXT("AccessThread"), [&]()
	{
		bSuccess &= TestTrue(TEXT("Acquiring Write Access"), MTAccessDetector.AcquireWriteAccess());
		bWriting1 = true;
		while (!bWriting2) { FPlatformProcess::SleepNoStats(0.01f); }
		bSuccess &= TestFalse(TEXT("Releasing Read Access"), MTAccessDetector.ReleaseWriteAccess());
		return true;
	});
	while (!bWriting1) { FPlatformProcess::SleepNoStats(0.01f); }
	bSuccess &= TestFalse(TEXT("Acquiring Write Access"), MTAccessDetector.AcquireWriteAccess());
	bWriting2 = true;
	AccessThread.Join();
	bSuccess &= TestTrue(TEXT("Releasing Write Access"), MTAccessDetector.ReleaseWriteAccess());

	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRWAccessDetector_ConcurentReadWriteTest, "System.Core.Misc.MTAccessDetector.ConcurrentReadWriteAccess", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FRWAccessDetector_ConcurentReadWriteTest::RunTest(const FString& Parameters)
{
	UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests SuppressCheckFailures;

	bool bReading = false;
	bool bWriting = false;
	UE_MT_DECLARE_RW_ACCESS_DETECTOR(MTAccessDetector);

	bool bSuccess = true;
	FThread AccessThread = FThread(TEXT("AccessThread"), [&]()
	{
		bSuccess &= TestTrue(TEXT("Acquiring Read Access"), MTAccessDetector.AcquireReadAccess());
		bReading = true;
		while (!bWriting) { FPlatformProcess::SleepNoStats(0.01f); }
		bSuccess &= TestFalse(TEXT("Releasing Read Access"), MTAccessDetector.ReleaseReadAccess());
		return true;
	});
	while (!bReading) { FPlatformProcess::SleepNoStats(0.01f); }
	bSuccess &= TestFalse(TEXT("Acquiring Write Access"), MTAccessDetector.AcquireWriteAccess());
	bWriting = true;
	AccessThread.Join();
	bSuccess &= TestTrue(TEXT("Releasing Write Access"), MTAccessDetector.ReleaseWriteAccess());

	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRWAccessDetector_WriteReentrance, "System.Core.Misc.MTAccessDetector.WriteReentrance", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FRWAccessDetector_WriteReentrance::RunTest(const FString& Parameters)
{
	UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests SuppressCheckFailures;

	UE_MT_DECLARE_RW_ACCESS_DETECTOR(MTAccessDetector);

	bool bSuccess = true;
	bSuccess &= TestTrue(TEXT("Acquiring 1st Write Access"), MTAccessDetector.AcquireWriteAccess());
	bSuccess &= TestFalse(TEXT("Acquiring 2nd Write Access"), MTAccessDetector.AcquireWriteAccess());
	bSuccess &= TestFalse(TEXT("Releasing Write Access"), MTAccessDetector.ReleaseWriteAccess());
	bSuccess &= TestTrue(TEXT("Releasing Write Access"), MTAccessDetector.ReleaseWriteAccess());

	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRWAccessDetector_ReadReentrance, "System.Core.Misc.MTAccessDetector.ReadReentrance", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FRWAccessDetector_ReadReentrance::RunTest(const FString& Parameters)
{
	UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests SuppressCheckFailures;

	UE_MT_DECLARE_RW_ACCESS_DETECTOR(MTAccessDetector);

	bool bSuccess = true;
	bSuccess &= TestTrue(TEXT("Acquiring Write Access"), MTAccessDetector.AcquireWriteAccess());
	bSuccess &= TestFalse(TEXT("Acquiring Read Access"), MTAccessDetector.AcquireReadAccess());
	bSuccess &= TestFalse(TEXT("Releasing Read Access"), MTAccessDetector.ReleaseReadAccess());
	bSuccess &= TestTrue(TEXT("Releasing Write Access"), MTAccessDetector.ReleaseWriteAccess());

	return bSuccess;
}

//----------------------------------------------------------------------//
// FRWRecursiveAccessDetector tests
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRWAccessDetector_RecursiveConcurentReadTest, "System.Core.Misc.MTAccessDetector.RecursiveConcurrentReadAccess", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FRWAccessDetector_RecursiveConcurentReadTest::RunTest(const FString& Parameters)
{
	bool bReading1 = false;
	bool bReading2 = false;
	UE_MT_DECLARE_RW_RECURSIVE_ACCESS_DETECTOR(MTAccessDetector);

	bool bSuccess = true;
	FThread AccessThread = FThread(TEXT("AccessThread"), [&]()
	{
		bSuccess &= TestTrue(TEXT("Acquiring Read Access 1"), MTAccessDetector.AcquireReadAccess());
		bReading1 = true;
		while (!bReading2) { FPlatformProcess::SleepNoStats(0.01f); }
		bSuccess &= TestTrue(TEXT("Releasing Read Access 1"), MTAccessDetector.ReleaseReadAccess());
		return true;
	});
	while (!bReading1) { FPlatformProcess::SleepNoStats(0.01f); }
	bSuccess &= TestTrue(TEXT("Acquiring Read Access 2"), MTAccessDetector.AcquireReadAccess());
	bReading2 = true;
	AccessThread.Join();
	bSuccess &= TestTrue(TEXT("Releasing Read Access 2"), MTAccessDetector.ReleaseReadAccess());

	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRWAccessDetector_RecursiveConcurentWriteTest, "System.Core.Misc.MTAccessDetector.RecursiveConcurrentWriteAccess", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FRWAccessDetector_RecursiveConcurentWriteTest::RunTest(const FString& Parameters)
{
	UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests SuppressCheckFailures;

	bool bWriting1 = false;
	bool bWriting2 = false;
	UE_MT_DECLARE_RW_RECURSIVE_ACCESS_DETECTOR(MTAccessDetector);

	bool bSuccess = true;
	FThread AccessThread = FThread(TEXT("AccessThread"), [&]()
	{
		bSuccess &= TestTrue(TEXT("Acquiring Write Access"), MTAccessDetector.AcquireWriteAccess());
		bWriting1 = true;
		while (!bWriting2) { FPlatformProcess::SleepNoStats(0.01f); }
		bSuccess &= TestFalse(TEXT("Releasing Read Access"), MTAccessDetector.ReleaseWriteAccess());
		return true;
	});
	while (!bWriting1) { FPlatformProcess::SleepNoStats(0.01f); }
	bSuccess &= TestFalse(TEXT("Acquiring Write Access"), MTAccessDetector.AcquireWriteAccess());
	bWriting2 = true;
	AccessThread.Join();
	bSuccess &= TestTrue(TEXT("Releasing Write Access"), MTAccessDetector.ReleaseWriteAccess());

	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRWAccessDetector_RecursiveConcurentReadWriteTest, "System.Core.Misc.MTAccessDetector.RecursiveConcurrentReadWriteAccess", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FRWAccessDetector_RecursiveConcurentReadWriteTest::RunTest(const FString& Parameters)
{
	UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests SuppressCheckFailures;

	bool bReading = false;
	bool bWriting = false;
	UE_MT_DECLARE_RW_RECURSIVE_ACCESS_DETECTOR(MTAccessDetector);

	bool bSuccess = true;
	FThread AccessThread = FThread(TEXT("AccessThread"), [&]()
	{
		bSuccess &= TestTrue(TEXT("Acquiring Read Access"), MTAccessDetector.AcquireReadAccess());
		bReading = true;
		while (!bWriting) { FPlatformProcess::SleepNoStats(0.01f); }
		bSuccess &= TestFalse(TEXT("Releasing Read Access"), MTAccessDetector.ReleaseReadAccess());
		return true;
	});
	while (!bReading) { FPlatformProcess::SleepNoStats(0.01f); }
	bSuccess &= TestFalse(TEXT("Acquiring Write Access"), MTAccessDetector.AcquireWriteAccess());
	bWriting = true;
	AccessThread.Join();
	bSuccess &= TestTrue(TEXT("Releasing Write Access"), MTAccessDetector.ReleaseWriteAccess());

	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRWAccessDetector_RecursiveWriteReentrance, "System.Core.Misc.MTAccessDetector.RecursiveWriteReentrance", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FRWAccessDetector_RecursiveWriteReentrance::RunTest(const FString& Parameters)
{
	UE_MT_DECLARE_RW_RECURSIVE_ACCESS_DETECTOR(MTAccessDetector);

	bool bSuccess = true;
	bSuccess &= TestTrue(TEXT("Acquiring 1st Write Access"), MTAccessDetector.AcquireWriteAccess());
	bSuccess &= TestTrue(TEXT("Acquiring 2nd Write Access"), MTAccessDetector.AcquireWriteAccess());
	bSuccess &= TestTrue(TEXT("Releasing Write Access"), MTAccessDetector.ReleaseWriteAccess());
	bSuccess &= TestTrue(TEXT("Releasing Write Access"), MTAccessDetector.ReleaseWriteAccess());

	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRWAccessDetector_RecursiveReadReentrance, "System.Core.Misc.MTAccessDetector.RecursiveReadReentrance", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FRWAccessDetector_RecursiveReadReentrance::RunTest(const FString& Parameters)
{
	UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests SuppressCheckFailures;

	UE_MT_DECLARE_RW_RECURSIVE_ACCESS_DETECTOR(MTAccessDetector);

	bool bSuccess = true;
	bSuccess &= TestTrue(TEXT("Acquiring Write Access"), MTAccessDetector.AcquireWriteAccess());
	bSuccess &= TestFalse(TEXT("Acquiring Read Access"), MTAccessDetector.AcquireReadAccess());
	bSuccess &= TestFalse(TEXT("Releasing Read Access"), MTAccessDetector.ReleaseReadAccess());
	bSuccess &= TestTrue(TEXT("Releasing Write Access"), MTAccessDetector.ReleaseWriteAccess());

	return bSuccess;
}

//----------------------------------------------------------------------//
// FRWFullyRecursiveAccessDetector tests
//----------------------------------------------------------------------//
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRWAccessDetector_FullyRecursiveConcurentReadTest, "System.Core.Misc.MTAccessDetector.FullyRecursiveConcurrentReadAccess", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FRWAccessDetector_FullyRecursiveConcurentReadTest::RunTest(const FString& Parameters)
{
	bool bReading1 = false;
	bool bReading2 = false;
	UE_MT_DECLARE_RW_FULLY_RECURSIVE_ACCESS_DETECTOR(MTAccessDetector);

	bool bSuccess = true;
	FThread AccessThread = FThread(TEXT("AccessThread"), [&]()
	{
		bSuccess &= TestTrue(TEXT("Acquiring Read Access 1"), MTAccessDetector.AcquireReadAccess());
		bReading1 = true;
		while (!bReading2) { FPlatformProcess::SleepNoStats(0.01f); }
		bSuccess &= TestTrue(TEXT("Releasing Read Access 1"), MTAccessDetector.ReleaseReadAccess());
		return true;
	});
	while (!bReading1) { FPlatformProcess::SleepNoStats(0.01f); }
	bSuccess &= TestTrue(TEXT("Acquiring Read Access 2"), MTAccessDetector.AcquireReadAccess());
	bReading2 = true;
	AccessThread.Join();
	bSuccess &= TestTrue(TEXT("Releasing Read Access 2"), MTAccessDetector.ReleaseReadAccess());

	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRWAccessDetector_FullyRecursiveConcurentWriteTest, "System.Core.Misc.MTAccessDetector.FullyRecursiveConcurrentWriteAccess", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FRWAccessDetector_FullyRecursiveConcurentWriteTest::RunTest(const FString& Parameters)
{
	UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests SuppressCheckFailures;

	bool bWriting1 = false;
	bool bWriting2 = false;
	UE_MT_DECLARE_RW_FULLY_RECURSIVE_ACCESS_DETECTOR(MTAccessDetector);

	bool bSuccess = true;
	FThread AccessThread = FThread(TEXT("AccessThread"), [&]()
	{
		bSuccess &= TestTrue(TEXT("Acquiring Write Access"), MTAccessDetector.AcquireWriteAccess());
		bWriting1 = true;
		while (!bWriting2) { FPlatformProcess::SleepNoStats(0.01f); }
		bSuccess &= TestFalse(TEXT("Releasing Read Access"), MTAccessDetector.ReleaseWriteAccess());
		return true;
	});
	while (!bWriting1) { FPlatformProcess::SleepNoStats(0.01f); }
	bSuccess &= TestFalse(TEXT("Acquiring Write Access"), MTAccessDetector.AcquireWriteAccess());
	bWriting2 = true;
	AccessThread.Join();
	bSuccess &= TestTrue(TEXT("Releasing Write Access"), MTAccessDetector.ReleaseWriteAccess());

	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRWAccessDetector_FullyRecursiveConcurentReadWriteTest, "System.Core.Misc.MTAccessDetector.FullyRecursiveConcurrentReadWriteAccess", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FRWAccessDetector_FullyRecursiveConcurentReadWriteTest::RunTest(const FString& Parameters)
{
	UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests SuppressCheckFailures;

	bool bReading = false;
	bool bWriting = false;
	UE_MT_DECLARE_RW_FULLY_RECURSIVE_ACCESS_DETECTOR(MTAccessDetector);

	bool bSuccess = true;
	FThread AccessThread = FThread(TEXT("AccessThread"), [&]()
	{
		bSuccess &= TestTrue(TEXT("Acquiring Read Access"), MTAccessDetector.AcquireReadAccess());
		bReading = true;
		while (!bWriting) { FPlatformProcess::SleepNoStats(0.01f); }
		bSuccess &= TestFalse(TEXT("Releasing Read Access"), MTAccessDetector.ReleaseReadAccess());
		return true;
	});
	while (!bReading) { FPlatformProcess::SleepNoStats(0.01f); }
	bSuccess &= TestFalse(TEXT("Acquiring Write Access"), MTAccessDetector.AcquireWriteAccess());
	bWriting = true;
	AccessThread.Join();
	bSuccess &= TestTrue(TEXT("Releasing Write Access"), MTAccessDetector.ReleaseWriteAccess());

	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRWAccessDetector_FullyRecursiveWriteReentrance, "System.Core.Misc.MTAccessDetector.FullyRecursiveWriteReentrance", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FRWAccessDetector_FullyRecursiveWriteReentrance::RunTest(const FString& Parameters)
{
	UE_MT_DECLARE_RW_FULLY_RECURSIVE_ACCESS_DETECTOR(MTAccessDetector);

	bool bSuccess = true;
	bSuccess &= TestTrue(TEXT("Acquiring 1st Write Access"), MTAccessDetector.AcquireWriteAccess());
	bSuccess &= TestTrue(TEXT("Acquiring 2nd Write Access"), MTAccessDetector.AcquireWriteAccess());
	bSuccess &= TestTrue(TEXT("Releasing Write Access"), MTAccessDetector.ReleaseWriteAccess());
	bSuccess &= TestTrue(TEXT("Releasing Write Access"), MTAccessDetector.ReleaseWriteAccess());

	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRWAccessDetector_FullyRecursiveReadReentrance, "System.Core.Misc.MTAccessDetector.FullyRecursiveReadReentrance", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
bool FRWAccessDetector_FullyRecursiveReadReentrance::RunTest(const FString& Parameters)
{
	UE_MT_DECLARE_RW_FULLY_RECURSIVE_ACCESS_DETECTOR(MTAccessDetector);

	bool bSuccess = true;
	bSuccess &= TestTrue(TEXT("Acquiring Write Access"), MTAccessDetector.AcquireWriteAccess());
	bSuccess &= TestTrue(TEXT("Acquiring Read Access"), MTAccessDetector.AcquireReadAccess());
	bSuccess &= TestTrue(TEXT("Releasing Read Access"), MTAccessDetector.ReleaseReadAccess());
	bSuccess &= TestTrue(TEXT("Releasing Write Access"), MTAccessDetector.ReleaseWriteAccess());

	return bSuccess;
}

/////////////////////////////////////////////////////////////////////////

namespace MTAccessDetector_Private
{
	using namespace UE::Tasks;

	// helper for testing concurrent cases
	class AUTORTFM_INFER FParallel
	{
	private:
		FTask Task;
		FTaskEvent TaskStarted{ UE_SOURCE_LOCATION };
		FTaskEvent FinishTask{ UE_SOURCE_LOCATION };

	public:
		template<typename PrologType, typename EpilogType>
		FParallel(PrologType&& Prolog, EpilogType&& Epilog)
		{
			Task.Launch(UE_SOURCE_LOCATION, [this, Prolog = MoveTemp(Prolog), Epilog = MoveTemp(Epilog)]
			{
				Prolog();

				TaskStarted.Trigger();
				FinishTask.Wait();

				Epilog();
			});

			TaskStarted.Wait();
		}

		~FParallel()
		{
			FinishTask.Trigger();
			Task.Wait();
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMRSWRecursiveAccessDetectorSingleThreadTest, "System.Core.MRSWRecursiveAccessDetector.SingleThread", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter);

bool FMRSWRecursiveAccessDetectorSingleThreadTest::RunTest(const FString& Parameters)
{
#pragma warning(push)
#pragma warning(disable:6001) // "Using uninitialized memory" warning

	{	// single instance
		UE_MT_DECLARE_MRSW_RECURSIVE_ACCESS_DETECTOR(AD);

		{
			UE_MT_SCOPED_READ_ACCESS(AD);
			UE_MT_SCOPED_READ_ACCESS(AD);
			UE_MT_SCOPED_WRITE_ACCESS(AD);
			UE_MT_SCOPED_WRITE_ACCESS(AD);
			UE_MT_SCOPED_READ_ACCESS(AD);
		}
	}

	{	// multiple nested instances
		UE_MT_DECLARE_MRSW_RECURSIVE_ACCESS_DETECTOR(Outer);
		UE_MT_DECLARE_MRSW_RECURSIVE_ACCESS_DETECTOR(Inner);

		UE_MT_SCOPED_READ_ACCESS(Outer);
		UE_MT_SCOPED_READ_ACCESS(Inner);
		UE_MT_SCOPED_WRITE_ACCESS(Outer);
		UE_MT_SCOPED_WRITE_ACCESS(Inner);
		UE_MT_SCOPED_WRITE_ACCESS(Outer);
		UE_MT_SCOPED_WRITE_ACCESS(Inner);
	}

	{	// destroying detector from inside access scope
		auto* AD = new FMRSWRecursiveAccessDetector;

		FMRSWRecursiveAccessDetector::FDestructionSentinel DestructionSentinel{ FMRSWRecursiveAccessDetector::EAccessType::Reader };
		AD->AcquireReadAccess(DestructionSentinel);

		delete AD;

		if (!DestructionSentinel.bDestroyed)
		{
			AD->ReleaseReadAccess(DestructionSentinel);  //-V774
		}
	}

	return true;

#pragma warning(pop)
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMRSWRecursiveAccessDetectorMultiThreadTest, "System.Core.MRSWRecursiveAccessDetector.MultiThread", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter);

bool FMRSWRecursiveAccessDetectorMultiThreadTest::RunTest(const FString& Parameters)
{
	bool bSuccess = true;

	{	// multireader, allowed
		FMRSWRecursiveAccessDetector AD;
		MTAccessDetector_Private::FParallel ParallelReaderScope([&AD] { AD.AcquireReadAccess(); }, [&AD] { AD.ReleaseReadAccess(); });
		bSuccess &= TestTrueExpr(AD.AcquireReadAccess());
		bSuccess &= TestTrueExpr(AD.ReleaseReadAccess());
	}

	{	// reader/writer, disallowed
		UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests SuppressCheckFailures;

		FMRSWRecursiveAccessDetector AD;
		MTAccessDetector_Private::FParallel ParallelReaderScope([&AD] { AD.AcquireReadAccess(); }, [&AD] { AD.ReleaseReadAccess(); });
		bSuccess &= TestFalseExpr(AD.AcquireWriteAccess()); // must assert on acquiring write access
		bSuccess &= TestFalseExpr(AD.ReleaseWriteAccess()); // the reader is still there
	}

	{	// multiwriter, disallowed
		UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests SuppressCheckFailures;

		FMRSWRecursiveAccessDetector AD;
		MTAccessDetector_Private::FParallel ParallelReaderScope([&AD] { AD.AcquireWriteAccess(); }, [&AD] { AD.ReleaseWriteAccess(); });
		bSuccess &= TestFalseExpr(AD.AcquireWriteAccess()); // must assert on acquiring write access
		bSuccess &= TestFalseExpr(AD.ReleaseWriteAccess()); // the writer is still there
	}

	return bSuccess;
}

namespace MTAccessDetector_Private
{
	using UE::Private::FMTAccessDetectorRaceReportScope;

	// long enough for a thread that can leave its access to do it
	constexpr float RaceReportDuration = 0.05f;

	// for what must happen, without hanging if it doesn't
	template <typename PredicateType>
	bool WaitFor(PredicateType&& Predicate)
	{
		for (int32 Index = 0; Index != 10000; ++Index)
		{
			if (Predicate())
			{
				return true;
			}
			FPlatformProcess::SleepNoStats(0.001f);
		}
		return false;
	}

	// `Acquire` and `Release` are done by another thread, that is in between when the calling thread does `Race`. `Race` must report
	// the race, and the other thread must not get out of `Release` before the report is done, unless it doesn't wait that long.
	bool TestRaceReport(FAutomationTestBase& Test, const FString& What, TFunctionRef<void()> Acquire, TFunctionRef<void()> Race, TFunctionRef<void()> Release, int32 NumExpectedReports = 1, bool bExpectHeld = true)
	{
		std::atomic<bool> bAcquired{ false };
		std::atomic<bool> bRelease{ false };
		std::atomic<bool> bReleasing{ false };
		std::atomic<bool> bReleased{ false };
		FThread AccessThread(TEXT("AccessThread"), [&bAcquired, &bRelease, &bReleasing, &bReleased, Acquire, Release]
		{
			Acquire();
			bAcquired = true;
			while (!bRelease) { FPlatformProcess::SleepNoStats(0.001f); }
			bReleasing = true;
			Release();
			bReleased = true;
		});
		while (!bAcquired) { FPlatformProcess::SleepNoStats(0.001f); }

		const uint32 RacingThreadId = FPlatformTLS::GetCurrentThreadId();
		int32 NumReports = 0;
		bool bReleasedDuringReport = false;
		{
			UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests SuppressCheckFailures([&bRelease, &bReleasing, &bReleased, &NumReports, &bReleasedDuringReport, RacingThreadId, bExpectHeld]
			{
				if (FPlatformTLS::GetCurrentThreadId() == RacingThreadId)
				{
					++NumReports;
					bRelease = true;
					WaitFor([&bReleasing] { return bReleasing.load(); });
					if (bExpectHeld)
					{
						FPlatformProcess::SleepNoStats(RaceReportDuration);
					}
					else
					{
						WaitFor([&bReleased] { return bReleased.load(); });
					}
					bReleasedDuringReport |= bReleased;
				}
			});

			Race();
			bRelease = true;
			AccessThread.Join();
		}

		bool bSuccess = true;
		bSuccess &= Test.TestEqual(*(What + TEXT(": races reported by the racing thread")), NumReports, NumExpectedReports);
		bSuccess &= Test.TestTrue(*(What + (bExpectHeld ? TEXT(": the other thread stayed in its access while the race was being reported") : TEXT(": the other thread stopped waiting for the race report"))), bReleasedDuringReport != bExpectHeld);
		return bSuccess;
	}

	template <typename AccessDetectorType>
	bool TestRaceReports(FAutomationTestBase& Test, const TCHAR* DetectorName)
	{
		bool bSuccess = true;

		{
			AccessDetectorType AD;
			bSuccess &= TestRaceReport(Test, FString::Printf(TEXT("%s writer, racing reader"), DetectorName),
				[&AD] { AD.AcquireWriteAccess(); }, [&AD] { AD.AcquireReadAccess(); }, [&AD] { AD.ReleaseWriteAccess(); });
			bSuccess &= Test.TestTrue(*FString::Printf(TEXT("%s writer, racing reader: no race once the writer is gone"), DetectorName), AD.ReleaseReadAccess());
			bSuccess &= Test.TestTrue(*FString::Printf(TEXT("%s writer, racing reader: usable after the race"), DetectorName), AD.AcquireWriteAccess() && AD.ReleaseWriteAccess());
		}

		{
			AccessDetectorType AD;
			bSuccess &= TestRaceReport(Test, FString::Printf(TEXT("%s writer, racing writer"), DetectorName),
				[&AD] { AD.AcquireWriteAccess(); }, [&AD] { AD.AcquireWriteAccess(); }, [&AD] { AD.ReleaseWriteAccess(); });
			bSuccess &= Test.TestTrue(*FString::Printf(TEXT("%s writer, racing writer: no race once the writer is gone"), DetectorName), AD.ReleaseWriteAccess());
			bSuccess &= Test.TestTrue(*FString::Printf(TEXT("%s writer, racing writer: usable after the race"), DetectorName), AD.AcquireWriteAccess() && AD.ReleaseWriteAccess());
		}

		{
			AccessDetectorType AD;
			bSuccess &= TestRaceReport(Test, FString::Printf(TEXT("%s reader, racing writer"), DetectorName),
				[&AD] { AD.AcquireReadAccess(); }, [&AD] { AD.AcquireWriteAccess(); }, [&AD] { AD.ReleaseReadAccess(); });
			bSuccess &= Test.TestTrue(*FString::Printf(TEXT("%s reader, racing writer: no race once the reader is gone"), DetectorName), AD.ReleaseWriteAccess());
			bSuccess &= Test.TestTrue(*FString::Printf(TEXT("%s reader, racing writer: usable after the race"), DetectorName), AD.AcquireWriteAccess() && AD.ReleaseWriteAccess());
		}

		return bSuccess;
	}

	template <typename AccessDetectorType>
	bool TestUpgradeRaceReport(FAutomationTestBase& Test, const TCHAR* DetectorName)
	{
		AccessDetectorType AD;

		bool bSuccess = TestRaceReport(Test, FString::Printf(TEXT("%s reader, racing upgrade to writer"), DetectorName),
			[&AD] { AD.AcquireReadAccess(); }, [&AD] { AD.AcquireReadAccess(); AD.UpgradeReadAccessToWriteAccess(); }, [&AD] { AD.ReleaseReadAccess(); });
		{
			// the upgrade has failed, which leaves both accesses acquired
			UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests SuppressCheckFailures;
			AD.ReleaseWriteAccess();
			AD.ReleaseReadAccess();
		}
		bSuccess &= Test.TestTrue(*FString::Printf(TEXT("%s reader, racing upgrade to writer: usable after the race"), DetectorName), AD.AcquireWriteAccess() && AD.ReleaseWriteAccess());

		return bSuccess;
	}

	enum class EAccess : uint8
	{
		None,
		Read,
		Write,
	};

	// The stress runs stop when they have run for this long in total: the cost of a race report and of yielding a thread depends
	// much on the platform.
	constexpr double StressTimeBudgetSeconds = 5.0;
	constexpr int32 NumStressRuns = 4;

	// Threads race on a detector. With two threads, each report is checked: the other thread must be in a racing access, and must stay
	// there for as long as the report lasts.
	template <typename AccessDetectorType>
	bool TestRaceReportsUnderStress(FAutomationTestBase& Test, const TCHAR* DetectorName, int32 NumThreads)
	{
		constexpr int32 MaxNumThreads = 4;
		const int32 NumAccesses = 400000 / NumThreads;
		check(NumThreads <= MaxNumThreads);

		FTestTimeBudget TimeBudget(StressTimeBudgetSeconds / NumStressRuns);

		AccessDetectorType AD;
		// the access each thread is in, from before it acquires it to after it has released it
		std::atomic<EAccess> Accesses[MaxNumThreads] = {};
		std::atomic<uint32> ThreadIds[MaxNumThreads] = {};
		std::atomic<int32> NumStartedThreads{ 0 };
		std::atomic<int32> NumReports{ 0 };
		std::atomic<int32> NumWrongReports{ 0 };

		{
			UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests SuppressCheckFailures([&Accesses, &ThreadIds, &NumReports, &NumWrongReports, NumThreads]
			{
				// the report of a race on another detector isn't ours
				int32 ThreadIndex = 0;
				while (ThreadIndex != NumThreads && ThreadIds[ThreadIndex] != FPlatformTLS::GetCurrentThreadId())
				{
					++ThreadIndex;
				}
				if (ThreadIndex == NumThreads)
				{
					return;
				}

				++NumReports;

				if (NumThreads == 2)
				{
					const EAccess Access = Accesses[ThreadIndex];
					for (int32 Index = 0; Index != 100; ++Index)
					{
						const EAccess OtherAccess = Accesses[1 - ThreadIndex];
						if (Access == EAccess::None || OtherAccess == EAccess::None || (Access == EAccess::Read && OtherAccess == EAccess::Read))
						{
							++NumWrongReports;
							break;
						}
						FPlatformProcess::YieldThread();
					}
				}
			});

			TArray<FThread> Threads;
			Threads.Reserve(NumThreads);
			for (int32 ThreadIndex = 0; ThreadIndex != NumThreads; ++ThreadIndex)
			{
				Threads.Emplace(TEXT("AccessThread"), [&AD, &Accesses, &ThreadIds, &NumStartedThreads, ThreadIndex, NumThreads, NumAccesses]
				{
					ThreadIds[ThreadIndex] = FPlatformTLS::GetCurrentThreadId();
					++NumStartedThreads;
					while (NumStartedThreads != NumThreads) { FPlatformProcess::YieldThread(); }

					uint32 Random = ThreadIndex + 1;
					for (int32 AccessIndex = 0; AccessIndex != NumAccesses; ++AccessIndex)
					{
						if ((AccessIndex & 255) == 0 && !FTestTimeBudget::HasTimeLeft())
						{
							break;
						}

						Random = Random * 1664525 + 1013904223;
						const bool bWrite = (Random >> 28) < 4;
						const bool bYield = ((Random >> 16) & 63) == 0;

						Accesses[ThreadIndex] = bWrite ? EAccess::Write : EAccess::Read;
						if (bWrite)
						{
							AD.AcquireWriteAccess();
							if (bYield) { FPlatformProcess::YieldThread(); }
							AD.ReleaseWriteAccess();
						}
						else
						{
							AD.AcquireReadAccess();
							if (bYield) { FPlatformProcess::YieldThread(); }
							AD.ReleaseReadAccess();
						}
						Accesses[ThreadIndex] = EAccess::None;

						// stays out of the detector at times, where a report about this thread would be wrong
						if (((Random >> 8) & 7) == 0) { FPlatformProcess::YieldThread(); }
					}
				});
			}

			for (FThread& Thread : Threads)
			{
				Thread.Join();
			}
		}

		bool bSuccess = true;
		bSuccess &= Test.TestTrue(*FString::Printf(TEXT("%s, %d threads: races were reported"), DetectorName, NumThreads), NumReports > 0);
		bSuccess &= Test.TestEqual(*FString::Printf(TEXT("%s, %d threads: reports with the other thread out of its racing access"), DetectorName, NumThreads), NumWrongReports.load(), 0);
		bSuccess &= Test.TestTrue(*FString::Printf(TEXT("%s, %d threads: usable after the races"), DetectorName, NumThreads), AD.AcquireWriteAccess() && AD.ReleaseWriteAccess());
		return bSuccess;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMTAccessDetectorRaceReportTest, "System.Core.Misc.MTAccessDetector.RaceReport", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter);

bool FMTAccessDetectorRaceReportTest::RunTest(const FString& Parameters)
{
	using namespace MTAccessDetector_Private;

	if (!FPlatformProcess::SupportsMultithreading())
	{
		return true;
	}

	bool bSuccess = true;

	// a thread that is preempted for long must not make the tests fail
	TGuardValue<float> MaxRaceReportWaitTime(UE::Private::GMaxRaceReportWaitTime, 600.0f);

	{	// race reports are exclusive, a thread can report from inside a report
		constexpr int32 NumReportThreads = 4;
		std::atomic<int32> NumWaiting{ 0 };
		std::atomic<int32> NumReporting{ 0 };
		std::atomic<int32> NumReported{ 0 };
		std::atomic<bool> bConcurrentReports{ false };

		TArray<FThread> ReportThreads;
		ReportThreads.Reserve(NumReportThreads);
		{
			FMTAccessDetectorRaceReportScope RaceReportScope;
			FMTAccessDetectorRaceReportScope NestedRaceReportScope;

			for (int32 Index = 0; Index != NumReportThreads; ++Index)
			{
				ReportThreads.Emplace(TEXT("ReportThread"), [&NumWaiting, &NumReporting, &NumReported, &bConcurrentReports]
				{
					++NumWaiting;
					FMTAccessDetectorRaceReportScope RaceReportScope;
					if (++NumReporting != 1)
					{
						bConcurrentReports = true;
					}
					FPlatformProcess::SleepNoStats(0.001f);
					--NumReporting;
					++NumReported;
				});
			}

			WaitFor([&NumWaiting] { return NumWaiting == NumReportThreads; });
			FPlatformProcess::SleepNoStats(RaceReportDuration);
			bSuccess &= TestEqual(TEXT("Reports done during another report"), NumReported.load(), 0);
		}

		for (FThread& ReportThread : ReportThreads)
		{
			ReportThread.Join();
		}
		bSuccess &= TestEqual(TEXT("Reports done"), NumReported.load(), NumReportThreads);
		bSuccess &= TestFalse(TEXT("Concurrent reports"), bConcurrentReports.load());
	}

	bSuccess &= TestRaceReports<FRWAccessDetector>(*this, TEXT("FRWAccessDetector"));
	bSuccess &= TestRaceReports<FRWRecursiveAccessDetector>(*this, TEXT("FRWRecursiveAccessDetector"));
	bSuccess &= TestRaceReports<FRWFullyRecursiveAccessDetector>(*this, TEXT("FRWFullyRecursiveAccessDetector"));
	bSuccess &= TestRaceReports<FMRSWRecursiveAccessDetector>(*this, TEXT("FMRSWRecursiveAccessDetector"));

	bSuccess &= TestUpgradeRaceReport<FRWAccessDetector>(*this, TEXT("FRWAccessDetector"));
	bSuccess &= TestUpgradeRaceReport<FRWRecursiveAccessDetector>(*this, TEXT("FRWRecursiveAccessDetector"));
	bSuccess &= TestUpgradeRaceReport<FRWFullyRecursiveAccessDetector>(*this, TEXT("FRWFullyRecursiveAccessDetector"));

	{	// copying is reading
		FMRSWRecursiveAccessDetector AD;
		bSuccess &= TestRaceReport(*this, TEXT("FMRSWRecursiveAccessDetector writer, racing copy"),
			[&AD] { AD.AcquireWriteAccess(); }, [&AD] { FMRSWRecursiveAccessDetector Copy(AD); }, [&AD] { AD.ReleaseWriteAccess(); });
		bSuccess &= TestTrue(TEXT("FMRSWRecursiveAccessDetector writer, racing copy: usable after the race"), AD.AcquireWriteAccess() && AD.ReleaseWriteAccess());
	}

	{	// the writer doesn't race with its own reader, that it can release
		FMRSWRecursiveAccessDetector AD;
		bSuccess &= TestRaceReport(*this, TEXT("FMRSWRecursiveAccessDetector writer and reader, racing reader"),
			[&AD] { AD.AcquireWriteAccess(); AD.AcquireReadAccess(); }, [&AD] { AD.AcquireReadAccess(); }, [&AD] { AD.ReleaseReadAccess(); AD.ReleaseWriteAccess(); });
		bSuccess &= TestTrue(TEXT("FMRSWRecursiveAccessDetector writer and reader, racing reader: no race once the writer is gone"), AD.ReleaseReadAccess());
		bSuccess &= TestTrue(TEXT("FMRSWRecursiveAccessDetector writer and reader, racing reader: usable after the race"), AD.AcquireWriteAccess() && AD.ReleaseWriteAccess());
	}

	{	// the reader doesn't race with its own writer, that it can release. the racing writer reports both the reader and the writer
		FMRSWRecursiveAccessDetector AD;
		bSuccess &= TestRaceReport(*this, TEXT("FMRSWRecursiveAccessDetector reader and writer, racing writer"),
			[&AD] { AD.AcquireReadAccess(); AD.AcquireWriteAccess(); }, [&AD] { AD.AcquireWriteAccess(); }, [&AD] { AD.ReleaseWriteAccess(); AD.ReleaseReadAccess(); }, 2);
		bSuccess &= TestTrue(TEXT("FMRSWRecursiveAccessDetector reader and writer, racing writer: no race once the reader is gone"), AD.ReleaseWriteAccess());
		bSuccess &= TestTrue(TEXT("FMRSWRecursiveAccessDetector reader and writer, racing writer: usable after the race"), AD.AcquireWriteAccess() && AD.ReleaseWriteAccess());
	}

	{
		FMRSWRecursiveAccessDetector AD;

		FMRSWRecursiveAccessDetector::FDestructionSentinel ReaderSentinel{ FMRSWRecursiveAccessDetector::EAccessType::Reader };
		bSuccess &= TestRaceReport(*this, TEXT("FMRSWRecursiveAccessDetector reader with destruction sentinel, racing writer"),
			[&AD, &ReaderSentinel] { AD.AcquireReadAccess(ReaderSentinel); }, [&AD] { AD.AcquireWriteAccess(); }, [&AD, &ReaderSentinel] { AD.ReleaseReadAccess(ReaderSentinel); });
		bSuccess &= TestTrue(TEXT("FMRSWRecursiveAccessDetector reader with destruction sentinel, racing writer: no race once the reader is gone"), AD.ReleaseWriteAccess());

		FMRSWRecursiveAccessDetector::FDestructionSentinel WriterSentinel{ FMRSWRecursiveAccessDetector::EAccessType::Writer };
		bSuccess &= TestRaceReport(*this, TEXT("FMRSWRecursiveAccessDetector writer with destruction sentinel, racing reader"),
			[&AD, &WriterSentinel] { AD.AcquireWriteAccess(WriterSentinel); }, [&AD] { AD.AcquireReadAccess(); }, [&AD, &WriterSentinel] { AD.ReleaseWriteAccess(WriterSentinel); });
		bSuccess &= TestTrue(TEXT("FMRSWRecursiveAccessDetector writer with destruction sentinel, racing reader: no race once the writer is gone"), AD.ReleaseReadAccess());

		bSuccess &= TestTrue(TEXT("FMRSWRecursiveAccessDetector destruction sentinel: usable after the races"), AD.AcquireWriteAccess() && AD.ReleaseWriteAccess());
	}

	bSuccess &= TestRaceReportsUnderStress<FRWAccessDetector>(*this, TEXT("FRWAccessDetector"), 2);
	bSuccess &= TestRaceReportsUnderStress<FRWAccessDetector>(*this, TEXT("FRWAccessDetector"), 4);
	bSuccess &= TestRaceReportsUnderStress<FMRSWRecursiveAccessDetector>(*this, TEXT("FMRSWRecursiveAccessDetector"), 2);
	bSuccess &= TestRaceReportsUnderStress<FMRSWRecursiveAccessDetector>(*this, TEXT("FMRSWRecursiveAccessDetector"), 4);

	{	// a thread doesn't wait for a report longer than the limit, unless the report is made by a check
		TGuardValue<float> ShortMaxRaceReportWaitTime(UE::Private::GMaxRaceReportWaitTime, RaceReportDuration / 10);

		{
			std::atomic<bool> bWaited{ false };
			FThread WaitThread;
			{
				FMTAccessDetectorRaceReportScope RaceReportScope;
				WaitThread = FThread(TEXT("WaitThread"), [&bWaited]
				{
					FMTAccessDetectorRaceReportScope RaceReportScope;
					bWaited = true;
				});
				bSuccess &= TestTrue(TEXT("Stopped waiting for a race report at the limit"), WaitFor([&bWaited] { return bWaited.load(); }));
			}
			WaitThread.Join();
		}

		{	// reported by an ensure
			FMRSWRecursiveAccessDetector AD;
			bSuccess &= TestRaceReport(*this, TEXT("Limited wait, FMRSWRecursiveAccessDetector writer, racing reader"),
				[&AD] { AD.AcquireWriteAccess(); }, [&AD] { AD.AcquireReadAccess(); }, [&AD] { AD.ReleaseWriteAccess(); }, 1, /*bExpectHeld*/ false);
			AD.ReleaseReadAccess();
		}

		{	// reported by a check
			FRWAccessDetector AD;
			bSuccess &= TestRaceReport(*this, TEXT("Limited wait, FRWAccessDetector writer, racing reader"),
				[&AD] { AD.AcquireWriteAccess(); }, [&AD] { AD.AcquireReadAccess(); }, [&AD] { AD.ReleaseWriteAccess(); });
			AD.ReleaseReadAccess();
		}
	}

	{	// the callstack of a writer that has released its access isn't reported
		FMRSWRecursiveAccessDetector AD;
		std::atomic<bool> bAcquired{ false };
		std::atomic<bool> bRelease{ false };
		FThread WriterThread(TEXT("WriterThread"), [&AD, &bAcquired, &bRelease]
		{
			AD.AcquireWriteAccess();
			bAcquired = true;
			while (!bRelease) { FPlatformProcess::SleepNoStats(0.001f); }
			AD.ReleaseWriteAccess();
		});
		while (!bAcquired) { FPlatformProcess::SleepNoStats(0.001f); }

		using UE::Private::FMTAccessDetectorSuppressCheckFailuresForUnitTests;
		bSuccess &= TestFalse(TEXT("The callstack of a writer in its access is reported as gone"), FMTAccessDetectorSuppressCheckFailuresForUnitTests::GetWriterThreadCallstack(AD, 1).StartsWith(TEXT("[gone")));
		bSuccess &= TestTrue(TEXT("The callstack of a writer that has released its access is reported as gone"), FMTAccessDetectorSuppressCheckFailuresForUnitTests::GetWriterThreadCallstack(AD, 2).StartsWith(TEXT("[gone")));

		bRelease = true;
		WriterThread.Join();
	}

	return bSuccess;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMRSWRecursiveAccessDetectorTrivialRelocationTest, "System.Core.MRSWRecursiveAccessDetector.TrivialRelocation", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter);

bool FMRSWRecursiveAccessDetectorTrivialRelocationTest::RunTest(const FString& Parameters)
{
#pragma warning(push)
#pragma warning(disable:6001) // "Using uninitialized memory" warning

#if 0
	{	// trivial relocation by shrinking a TArray while read-accessed is not supported by the race detector. asserts, must provide a useful message
		TArray<FMRSWRecursiveAccessDetector> Arr;

		Arr.AddDefaulted();
		Arr.AddDefaulted();

		Arr[1].AcquireReadAccess(); // acquire read access on the old instance

		Arr.RemoveAtSwap(0); // remove the unused first element

		Arr.Shrink(); // trigger trivial relocation

		Arr[0].ReleaseReadAccess(); // release read access on the new broken instance
	}
#endif

	{	// trivial relocation by shrinking a TArray while write-accessed is supported by the race detector
		TArray<FMRSWRecursiveAccessDetector> Arr;

		Arr.AddDefaulted();
		Arr.AddDefaulted();

		Arr[1].AcquireWriteAccess(); // acquire access on the old instance

		Arr.RemoveAtSwap(0); // remove the unused first element

		Arr.Shrink(); // trigger trivial relocation

		Arr[0].ReleaseWriteAccess(); // release access on the new broken instance
	}

	return true;

#pragma warning(pop)
}

template<uint64 Num, typename AccessDetectorType>
void RWAccessDetectorPerfTest()
{
	AccessDetectorType AD;
	for (int i = 0; i != Num; ++i)
	{
		AD.AcquireReadAccess();
		AD.ReleaseReadAccess();
	}
	for (int i = 0; i != Num; ++i)
	{
		AD.AcquireWriteAccess();
		AD.ReleaseWriteAccess();
	}
}

template<uint64 Num, typename AccessDetectorType>
void RWAccessDetectorConcurrentReadersPerfTest()
{
	using namespace UE::Tasks;

	AccessDetectorType AD;
	auto Reader = [&AD]
	{
		for (uint64 i = 0; i != Num; ++i)
		{
			AD.AcquireReadAccess();
			AD.ReleaseReadAccess();
		}
	};

	TArray<FTask> Tasks;
	for (int i = 0; i != 3; ++i)
	{
		auto TaskBody = Reader;
		Tasks.Add(Launch(UE_SOURCE_LOCATION, MoveTemp(TaskBody)));
	}

	Reader();

	Wait(Tasks);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRWRecursiveAccessDetectorPerfTest, "System.Core.RWRecursiveAccessDetector.Perf", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter);

bool FRWRecursiveAccessDetectorPerfTest::RunTest(const FString& Parameters)
{
	UE_BENCHMARK(5, RWAccessDetectorPerfTest<1'000'000, FRWAccessDetector>);
	UE_BENCHMARK(5, RWAccessDetectorPerfTest<1'000'000, FRWRecursiveAccessDetector>);
	UE_BENCHMARK(5, RWAccessDetectorPerfTest<1'000'000, FRWFullyRecursiveAccessDetector>);
	UE_BENCHMARK(5, RWAccessDetectorPerfTest<1'000'000, FMRSWRecursiveAccessDetector>);

	UE_BENCHMARK(5, RWAccessDetectorConcurrentReadersPerfTest<1'000'000, FRWAccessDetector>);
	UE_BENCHMARK(5, RWAccessDetectorConcurrentReadersPerfTest<1'000'000, FRWRecursiveAccessDetector>);
	UE_BENCHMARK(5, RWAccessDetectorConcurrentReadersPerfTest<1'000'000, FRWFullyRecursiveAccessDetector>);
	UE_BENCHMARK(5, RWAccessDetectorConcurrentReadersPerfTest<1'000'000, FMRSWRecursiveAccessDetector>);

	return true;
}

#endif // ENABLE_MT_DETECTOR && WITH_DEV_AUTOMATION_TESTS
