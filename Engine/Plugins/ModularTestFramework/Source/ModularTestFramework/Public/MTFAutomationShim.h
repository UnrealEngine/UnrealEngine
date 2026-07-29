// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeLock.h"
#include "Misc/TransactionallySafeCriticalSection.h"

#if WITH_MODULAR_TEST_RUNNER

/**
 * FAutomationTestBase shim owned by UModularTest / UModularTestSuite. The base ctor
 * auto-registers with FAutomationTestFramework's singleton; this ctor unregisters
 * because the executor dispatches via its own registry. Flags arrive pre-translated
 * and aren't read again post-unregister.
 */
class FMTFAutomationShim : public FAutomationTestBase
{
public:
	FMTFAutomationShim(const FString& InName, EAutomationTestFlags InFlags)
		: FAutomationTestBase(InName, /*bComplex*/ false)
		, Flags(InFlags)
	{
		FAutomationTestFramework::Get().UnregisterAutomationTest(TestName);
	}

	virtual EAutomationTestFlags GetTestFlags() const override { return Flags; }
	virtual FString GetBeautifiedTestName() const override { return TestName; }
	virtual uint32 GetRequiredDeviceNum() const override { return 1; }

	virtual void GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const override
	{
		checkNoEntry();
	}

	virtual bool RunTest(const FString& Parameters) override
	{
		checkNoEntry();
		return false;
	}

	const FAutomationTestExecutionInfo& GetExecutionInfoRef() const { return ExecutionInfo; }

	void FinalizeForReporting(bool bInSuccessful, double InDuration)
	{
		ExecutionInfo.bSuccessful = bInSuccessful;
		ExecutionInfo.Duration = InDuration;
	}

	// The emitted Info carries executor-synthesized entries (skips, setup-failure rewrites) that exist nowhere else; mirror it for OnTestEnd observers.
	void FinalizeForReporting(const FAutomationTestExecutionInfo& Info)
	{
		UE::TScopeLock Lock(ReportingLock);

		// Telemetry and analytics live only on the shim; the emitted Info never carries them.
		TArray<FAutomationTelemetryData> SavedTelemetry = MoveTemp(ExecutionInfo.TelemetryItems);
		TArray<FString> SavedAnalytics = MoveTemp(ExecutionInfo.AnalyticsItems);
		FString SavedTelemetryStorage = MoveTemp(ExecutionInfo.TelemetryStorage);

		ExecutionInfo.Clear();

		for (const FAutomationExecutionEntry& Entry : Info.GetEntries())
		{
			ExecutionInfo.AddEvent(Entry.Event, 0, false);
		}

		ExecutionInfo.TelemetryItems = MoveTemp(SavedTelemetry);
		ExecutionInfo.AnalyticsItems = MoveTemp(SavedAnalytics);
		ExecutionInfo.TelemetryStorage = MoveTemp(SavedTelemetryStorage);
		ExecutionInfo.bSuccessful = Info.bSuccessful;
		ExecutionInfo.Duration = Info.Duration;
	}

	// The log capture reports from any thread; the reporting lock keeps those writes out of the finalize rewrite.
	void ReportError(const FString& Message)
	{
		UE::TScopeLock Lock(ReportingLock);
		AddError(Message);
	}

	void ReportWarning(const FString& Message)
	{
		UE::TScopeLock Lock(ReportingLock);
		AddWarning(Message);
	}

	void ReportInfo(const FString& Message)
	{
		UE::TScopeLock Lock(ReportingLock);
		AddInfo(Message);
	}

	// Internal capture sink; bypasses AddWarning's matcher, which mutates the tallies HasMetExpectedErrors verifies.
	void ReportCapturedRecord(const FString& MatchText, const FString& RecordText, bool bAsError)
	{
		UE::TScopeLock Lock(ReportingLock);

		if (IsInGameThread())
		{
			if (!IsExpectedMessageReadOnly(MatchText))
			{
				ExecutionInfo.AddEvent(FAutomationEvent(bAsError ? EAutomationEventType::Error : EAutomationEventType::Warning, RecordText), 0, false);
			}

			return;
		}

		PendingCapturedRecords.Add({MatchText, RecordText, bAsError});
	}

	// Game-thread only; the report build drains after the capture detaches so queued records land in the emitted Info.
	void DrainPendingCapturedRecords()
	{
		UE::TScopeLock Lock(ReportingLock);

		for (const FPendingCapturedRecord& Pending : PendingCapturedRecords)
		{
			if (!IsExpectedMessageReadOnly(Pending.MatchText))
			{
				ExecutionInfo.AddEvent(FAutomationEvent(Pending.bAsError ? EAutomationEventType::Error : EAutomationEventType::Warning, Pending.RecordText), 0, false);
			}
		}

		PendingCapturedRecords.Reset();
	}

	// Game-thread snapshot for the executor's report build; the lock orders it against any capture write still in flight.
	void CopyEntriesForReport(TArray<FAutomationExecutionEntry>& OutEntries)
	{
		UE::TScopeLock Lock(ReportingLock);
		OutEntries = ExecutionInfo.GetEntries();
	}

	// ClearExecutionInfo takes no lock of its own; a reset under the reporting lock cannot tear a concurrent append.
	void ClearReported()
	{
		UE::TScopeLock Lock(ReportingLock);
		ClearExecutionInfo();
		PendingCapturedRecords.Reset();
	}

private:
	struct FPendingCapturedRecord
	{
		FString MatchText;
		FString RecordText;
		bool bAsError = false;
	};

	// Game-thread only: engine GetExpectedMessages takes no lock. Matches on copies because Matches mutates
	// its tally, and includes suppressed declarations.
	bool IsExpectedMessageReadOnly(const FString& Message) const
	{
		TArray<FAutomationExpectedMessage> ExpectedMessageCopies;
		GetExpectedMessages(ExpectedMessageCopies, true, ELogVerbosity::All);

		for (FAutomationExpectedMessage& Expected : ExpectedMessageCopies)
		{
			if (Expected.Matches(Message))
			{
				return true;
			}
		}

		return false;
	}

	EAutomationTestFlags Flags;
	FTransactionallySafeCriticalSection ReportingLock;
	TArray<FPendingCapturedRecord> PendingCapturedRecords;
};

#else // !WITH_MODULAR_TEST_RUNNER

class FMTFAutomationShim
{
};

#endif // WITH_MODULAR_TEST_RUNNER
