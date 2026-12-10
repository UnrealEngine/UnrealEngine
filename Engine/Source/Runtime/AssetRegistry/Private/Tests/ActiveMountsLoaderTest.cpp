// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry.h"
#include "AssetRegistryPrivate.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "HAL/ConsoleManager.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Misc/Timespan.h"
#include "Tasks/Task.h"
#include "Templates/SharedPointer.h"

#include <atomic>

static FAutoConsoleCommand AssetRegistry_ActiveMounts_Initialize_Command(
	TEXT("AssetRegistry.ActiveMounts.Initialize"),
	TEXT("Initializes the ActiveMounts system, if not already done so by game code. Logs an error if ActiveMounts are not enabled."),
	FConsoleCommandDelegate::CreateLambda([]()
		{
			IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
			AssetRegistry.ActiveMountsInitialize();
			if (!AssetRegistry.ActiveMountsIsEnabled())
			{
				UE_LOGF(LogAssetRegistry, Error,
					"Could not initialize ActiveMounts; it is not enabled. Launch a client config with -ActiveMountsLoading=1");
			}
		}),
	ECVF_Cheat);

namespace UE::AssetRegistry::ActiveMountsTest
{

/**
 * Number of seconds a test will wait for its asynchronous operations before reporting them as a deadlock. Generous,
 * because these tests deliberately issue more concurrent operations than the runtime has worker threads.
 */
constexpr double MaxWaitSeconds = 120.0;

/** A mock object that represents an AssetRegistry.bin file path. */
struct FMockProvider
{
	FString FilePath;
	TArray<FString> MountPointNames;
};

/**
 * Returns the AssetRegistry if the ActiveMounts tests can run in the current configuration, otherwise null.
 * Logs a message if ActiveMounts are enabled but are not yet available.
 */
UAssetRegistryImpl* GetAssetRegistryForTest(FAutomationTestBase& Test)
{
	UAssetRegistryImpl* AssetRegistry = Cast<UAssetRegistryImpl>(IAssetRegistry::Get());
	if (!AssetRegistry || !AssetRegistry->ActiveMountsIsEnabled())
	{
		return nullptr;
	}
	if (!AssetRegistry->ActiveMountsTestIsInitialized())
	{
		Test.AddInfo(TEXT("ActiveMountsInitialize has not been called yet. Running the ActiveMounts tests before ")
			TEXT("ActiveMountsInitialize is not supported. Run console command AssetRegistry.ActiveMounts.Initialize."));
		return nullptr;
	}
	return AssetRegistry;
}

/** Root directory for the mock AssetRegistry.bin file paths; these are identifiers and are not created on disk. */
FString GetTestDirectory()
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("ActiveMountsTest"));
}

/**
 * Creates and adds NumProviders mock AssetProviders, each owning NumMountPointsPerProvider MountPoints,
 * and removes them on destruction. AssetProvider StateFile names and MountPoints are shared between tests.
 */
class FMockProviderScope
{
public:
	FMockProviderScope(UAssetRegistryImpl& InUARI, int32 NumProviders, int32 NumMountPointsPerProvider);
	~FMockProviderScope();

	FMockProviderScope(const FMockProviderScope&) = delete;
	FMockProviderScope& operator=(const FMockProviderScope&) = delete;

	/**
	 * Skip the unregistration of the mock providers when leaving scope. Used when a test gives up waiting on its
	 * asynchronous operations; unregistering would block on the same operations that already failed to complete.
	 */
	void Abandon()
	{
		bAbandoned = true;
	}

	TConstArrayView<FMockProvider> GetProviders() const
	{
		return Providers;
	}

	const FMockProvider& operator[](int32 Index) const
	{
		return Providers[Index];
	}

private:
	UAssetRegistryImpl& UARI;
	TArray<FMockProvider> Providers;
	bool bAbandoned = false;
};

FMockProviderScope::FMockProviderScope(UAssetRegistryImpl& InUARI, int32 NumProviders, int32 NumMountPointsPerProvider)
	: UARI(InUARI)
{
	const FString Directory = GetTestDirectory();

	Providers.Reserve(NumProviders);
	for (int32 ProviderIndex = 0; ProviderIndex < NumProviders; ++ProviderIndex)
	{
		FMockProvider& Provider = Providers.AddDefaulted_GetRef();
		Provider.FilePath = FPaths::Combine(Directory,
			FString::Printf(TEXT("MockAssetProvider%d.bin"), ProviderIndex));
		Provider.MountPointNames.Reserve(NumMountPointsPerProvider);
		for (int32 MountPointIndex = 0; MountPointIndex < NumMountPointsPerProvider; ++MountPointIndex)
		{
			Provider.MountPointNames.Add(
				FString::Printf(TEXT("/ActiveMountsTestP%dM%d/"), ProviderIndex, MountPointIndex));
		}

		UARI.ActiveMountsTestAddMockAssetProvider(Provider.FilePath, Provider.MountPointNames);
	}
}

FMockProviderScope::~FMockProviderScope()
{
	if (bAbandoned)
	{
		return;
	}
	for (const FMockProvider& Provider : Providers)
	{
		// RemoveMockAssetProvider unregisters the provider first if it is still registered.
		UARI.ActiveMountsTestRemoveMockAssetProvider(Provider.FilePath);
	}
}

/** Converts the MountPoint names of a provider into the view-of-views that the Load/Unload functions take. */
TArray<FStringView> MakeMountPointNameViews(const FMockProvider& Provider)
{
	TArray<FStringView> Result;
	Result.Reserve(Provider.MountPointNames.Num());
	for (const FString& MountPointName : Provider.MountPointNames)
	{
		Result.Add(MountPointName);
	}
	return Result;
}

/** Waits for the completions issued by a test's work. Return whether all expected completed by the deadline. */
bool WaitForCompletions(UAssetRegistryImpl& UARI, const std::atomic<int32>& NumIssued,
	const std::atomic<int32>& NumCompleted, double Deadline)
{
	for (;;)
	{
		UARI.ActiveMountsTestWaitJoin();

		// WaitJoin can return while our OnComplete function is still running, so retry if not yet finished.
		if (NumCompleted.load(std::memory_order_relaxed) >= NumIssued.load(std::memory_order_relaxed))
		{
			return true;
		}
		if (FPlatformTime::Seconds() >= Deadline)
		{
			return false;
		}
		FPlatformProcess::Sleep(0.001f);
	}
}

/** Shared state for the stress test's worker tasks. Might outlive the test if the test times out. */
struct FStressState
{
	UAssetRegistryImpl* UARI = nullptr;
	TArray<FMockProvider> Providers;
	/** Number of asynchronous operations issued that promised to call a completion callback. */
	std::atomic<int32> NumIssued{ 0 };
	/** Number of those completion callbacks that ran. */
	std::atomic<int32> NumCompleted{ 0 };
};

using FStressStateRef = TSharedRef<FStressState, ESPMode::ThreadSafe>;

/**
 * Issues a deterministic sequence, generated by RandomStream on a deterministic seed, of ActiveMounts operations
 * against mock AssetProviders.
 */
void RunStressWorker(FStressStateRef State, int32 WorkerIndex, int32 NumIterations)
{
	UAssetRegistryImpl& UARI = *State->UARI;
	FRandomStream Random(WorkerIndex * 7919 + 13);

	for (int32 Iteration = 0; Iteration < NumIterations; ++Iteration)
	{
		const FMockProvider& Provider = State->Providers[Random.RandRange(0, State->Providers.Num() - 1)];
		const TArray<FStringView> MountPointNames = MakeMountPointNameViews(Provider);
		const bool bUnloadFirst = Random.RandRange(0, 1) != 0;

		switch (Random.RandRange(0, 7))
		{
		case 0:
			UARI.ActiveMountsRegisterAndLoadFilePathSynchronous(Provider.FilePath);
			break;

		case 1:
			State->NumIssued.fetch_add(1, std::memory_order_relaxed);
			UARI.ActiveMountsRegisterAndLoadFilePathAsync(Provider.FilePath,
				[State](bool)
				{
					State->NumCompleted.fetch_add(1, std::memory_order_relaxed);
				});
			break;

		case 2:
			UARI.ActiveMountsUnregisterFilePathSynchronous(Provider.FilePath, bUnloadFirst);
			break;

		case 3:
			State->NumIssued.fetch_add(1, std::memory_order_relaxed);
			UARI.ActiveMountsUnregisterFilePathAsync(Provider.FilePath, bUnloadFirst,
				[State]()
				{
					State->NumCompleted.fetch_add(1, std::memory_order_relaxed);
				});
			break;

		case 4:
			State->NumIssued.fetch_add(1, std::memory_order_relaxed);
			UARI.ActiveMountsLoadAsync(MountPointNames,
				[State](bool)
				{
					State->NumCompleted.fetch_add(1, std::memory_order_relaxed);
				});
			break;

		case 5:
			State->NumIssued.fetch_add(1, std::memory_order_relaxed);
			UARI.ActiveMountsUnloadAsync(MountPointNames,
				[State](bool)
				{
					State->NumCompleted.fetch_add(1, std::memory_order_relaxed);
				});
			break;

		case 6:
			// The query functions take the same locks as everything else; they must not deadlock against the
			// operations running on the other workers. Their results are racy so there is nothing to verify here.
			for (const FString& MountPointName : Provider.MountPointNames)
			{
				UARI.ActiveMountsIsLoaded(MountPointName);
			}
			UARI.ActiveMountsIsInProgress();
			break;

		default:
			State->NumIssued.fetch_add(1, std::memory_order_relaxed);
			UARI.ActiveMountsReportWhenIdle(
				[State]()
				{
					State->NumCompleted.fetch_add(1, std::memory_order_relaxed);
				});
			break;
		}
	}
}

} // namespace UE::AssetRegistry::ActiveMountsTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FActiveMountsStressTest, "System.AssetRegistry.ActiveMounts.RegisterStressTest",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter);

bool FActiveMountsStressTest::RunTest(const FString& Parameters)
{
	using namespace UE::AssetRegistry::ActiveMountsTest;

	UAssetRegistryImpl* AssetRegistry = GetAssetRegistryForTest(*this);
	if (!AssetRegistry)
	{
		// GetAssetRegistryForTest reported an error if necessary.
		return true;
	}
	UAssetRegistryImpl& UARI = *AssetRegistry;

	constexpr int32 NumProviders = 8;
	constexpr int32 NumMountPointsPerProvider = 2;
	// More workers than a memory constrained runtime has worker threads, so that the synchronous operations issued
	// from within the workers have to make progress by retracting the tasks they are waiting on.
	constexpr int32 NumWorkers = 16;
	constexpr int32 NumIterationsPerWorker = 24;

	FMockProviderScope Mocks(UARI, NumProviders, NumMountPointsPerProvider);

	FStressStateRef State = MakeShared<FStressState, ESPMode::ThreadSafe>();
	State->UARI = &UARI;
	State->Providers = TArray<FMockProvider>(Mocks.GetProviders());

	TArray<UE::Tasks::FTask> Workers;
	Workers.Reserve(NumWorkers);
	for (int32 WorkerIndex = 0; WorkerIndex < NumWorkers; ++WorkerIndex)
	{
		Workers.Add(UE::Tasks::Launch(UE_SOURCE_LOCATION,
			[State, WorkerIndex]()
			{
				RunStressWorker(State, WorkerIndex, NumIterationsPerWorker);
			}));
	}

	const double Deadline = FPlatformTime::Seconds() + MaxWaitSeconds;
	for (UE::Tasks::FTask& Worker : Workers)
	{
		const double SecondsRemaining = Deadline - FPlatformTime::Seconds();
		if (SecondsRemaining <= 0.0 || !Worker.Wait(FTimespan::FromSeconds(SecondsRemaining)))
		{
			AddError(TEXT("A stress test worker did not finish its ActiveMounts operations within the time limit; ")
				TEXT("this is likely a deadlock. Leaving the mock AssetProviders registered because unregistering ")
				TEXT("them would block on the same operations."));
			Mocks.Abandon();
			return false;
		}
	}

	if (!WaitForCompletions(UARI, State->NumIssued, State->NumCompleted, Deadline))
	{
		AddError(FString::Printf(
			TEXT("Only %d of the %d asynchronous ActiveMounts operations issued by the stress test called their ")
			TEXT("completion callback, even though no ActiveMounts work remains outstanding."),
			State->NumCompleted.load(), State->NumIssued.load()));
		Mocks.Abandon();
		return false;
	}

	// Every operation promised exactly one completion callback, so a mismatch in either direction is a lost or a
	// duplicated continuation.
	TestEqual(TEXT("Number of ActiveMounts completion callbacks run by the stress test"),
		State->NumCompleted.load(), State->NumIssued.load());

	// The synchronous unregister below is the same call the mock scope makes when it leaves scope; doing it here as
	// well confirms that the system is still able to service a simple synchronous request after the stress run.
	for (const FMockProvider& Provider : Mocks.GetProviders())
	{
		UARI.ActiveMountsUnregisterFilePathSynchronous(Provider.FilePath, true /* bUnloadFirst */);
		for (const FString& MountPointName : Provider.MountPointNames)
		{
			TestFalse(FString::Printf(
				TEXT("MountPoint '%s' is loaded after its AssetProvider was unregistered"), *MountPointName),
				UARI.ActiveMountsIsLoaded(MountPointName));
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FActiveMountsRegistrationOrderTest,
	"System.AssetRegistry.ActiveMounts.RegistrationOrder",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter);

/**
 * Verifies the contract documented on FPendingRegistrationOp: Register and Unregister calls on the same AssetProvider
 * are activated and completed in the order in which they were called, even when each call is made before the previous
 * one has finished and is therefore deferred onto PendingRegistrationOps.
 */
bool FActiveMountsRegistrationOrderTest::RunTest(const FString& Parameters)
{
	using namespace UE::AssetRegistry::ActiveMountsTest;

	UAssetRegistryImpl* AssetRegistry = GetAssetRegistryForTest(*this);
	if (!AssetRegistry)
	{
		// GetAssetRegistryForTest reported an error if necessary.
		return true;
	}
	UAssetRegistryImpl& UARI = *AssetRegistry;

	FMockProviderScope Mocks(UARI, 1 /* NumProviders */, 2 /* NumMountPointsPerProvider */);
	const FMockProvider& Provider = Mocks[0];

	struct FOrderState
	{
		FCriticalSection Lock;
		TArray<int32> CompletionOrder;
		std::atomic<int32> NumIssued{ 0 };
		std::atomic<int32> NumCompleted{ 0 };

		void Record(int32 OpIndex)
		{
			{
				FScopeLock ScopeLock(&Lock);
				CompletionOrder.Add(OpIndex);
			}
			NumCompleted.fetch_add(1, std::memory_order_relaxed);
		}
	};
	TSharedRef<FOrderState, ESPMode::ThreadSafe> State = MakeShared<FOrderState, ESPMode::ThreadSafe>();

	// Issue all five operations back to back without waiting, so that each one arrives while the previous one is
	// still in a transition state and has to be deferred.
	constexpr int32 NumOps = 5;
	State->NumIssued.store(NumOps, std::memory_order_relaxed);
	UARI.ActiveMountsRegisterAndLoadFilePathAsync(Provider.FilePath, [State](bool) { State->Record(0); });
	UARI.ActiveMountsUnregisterFilePathAsync(Provider.FilePath, true /* bUnloadFirst */, [State]() { State->Record(1); });
	UARI.ActiveMountsRegisterAndLoadFilePathAsync(Provider.FilePath, [State](bool) { State->Record(2); });
	UARI.ActiveMountsUnregisterFilePathAsync(Provider.FilePath, false /* bUnloadFirst */, [State]() { State->Record(3); });
	UARI.ActiveMountsRegisterAndLoadFilePathAsync(Provider.FilePath, [State](bool) { State->Record(4); });

	const double Deadline = FPlatformTime::Seconds() + MaxWaitSeconds;
	if (!WaitForCompletions(UARI, State->NumIssued, State->NumCompleted, Deadline))
	{
		AddError(FString::Printf(
			TEXT("Only %d of the %d interleaved Register/Unregister operations called their completion callback."),
			State->NumCompleted.load(), NumOps));
		Mocks.Abandon();
		return false;
	}

	TArray<int32> CompletionOrder;
	{
		FScopeLock ScopeLock(&State->Lock);
		CompletionOrder = State->CompletionOrder;
	}
	bool bInOrder = CompletionOrder.Num() == NumOps;
	for (int32 OpIndex = 0; bInOrder && OpIndex < NumOps; ++OpIndex)
	{
		bInOrder = CompletionOrder[OpIndex] == OpIndex;
	}
	if (!bInOrder)
	{
		FString OrderStr;
		for (int32 CompletedOpIndex : CompletionOrder)
		{
			if (!OrderStr.IsEmpty())
			{
				OrderStr += TEXT(", ");
			}
			OrderStr += FString::FromInt(CompletedOpIndex);
		}
		AddError(FString::Printf(
			TEXT("Register and Unregister operations on one AssetProvider did not complete in the order they were ")
			TEXT("called. Expected 0, 1, 2, 3, 4 but completed in the order %s."), *OrderStr));
	}

	// The last operation was a Register, so the provider's MountPoints should be loaded again.
	for (const FString& MountPointName : Provider.MountPointNames)
	{
		TestTrue(FString::Printf(
			TEXT("MountPoint '%s' is loaded after the final Register in the sequence"), *MountPointName),
			UARI.ActiveMountsIsLoaded(MountPointName));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FActiveMountsUnregisterWithPendingWorkTest,
	"System.AssetRegistry.ActiveMounts.UnregisterWithPendingWork",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter);

/**
 * Verifies the FUnregisterData continuations: an Unregister issued while a load or an unload for the same
 * AssetProvider is still in flight must wait for that work through its continuations rather than by blocking, and
 * must still call its completion callback exactly once.
 */
bool FActiveMountsUnregisterWithPendingWorkTest::RunTest(const FString& Parameters)
{
	using namespace UE::AssetRegistry::ActiveMountsTest;

	UAssetRegistryImpl* AssetRegistry = GetAssetRegistryForTest(*this);
	if (!AssetRegistry)
	{
		// GetAssetRegistryForTest reported an error if necessary.
		return true;
	}
	UAssetRegistryImpl& UARI = *AssetRegistry;

	// One provider per case, so that a case which leaves the provider in an unexpected state cannot affect the next.
	FMockProviderScope Mocks(UARI, 3 /* NumProviders */, 2 /* NumMountPointsPerProvider */);

	struct FCaseState
	{
		std::atomic<int32> NumIssued{ 0 };
		std::atomic<int32> NumCompleted{ 0 };

		void Complete()
		{
			NumCompleted.fetch_add(1, std::memory_order_relaxed);
		}
	};

	// Case 0: unregister with bUnloadFirst=true while an unload of the same MountPoints is already in flight.
	// Case 1: unregister with bUnloadFirst=true while a reload of the same MountPoints is in flight; the unregister
	//         has to cancel the load and then wait for the unload it requests itself.
	// Case 2: the same as case 1 but with bUnloadFirst=false, which waits only on the in-flight load.
	for (int32 CaseIndex = 0; CaseIndex < 3; ++CaseIndex)
	{
		const FMockProvider& Provider = Mocks[CaseIndex];
		const TArray<FStringView> MountPointNames = MakeMountPointNameViews(Provider);
		const bool bUnloadFirst = CaseIndex != 2;
		const double Deadline = FPlatformTime::Seconds() + MaxWaitSeconds;

		TSharedRef<FCaseState, ESPMode::ThreadSafe> State = MakeShared<FCaseState, ESPMode::ThreadSafe>();

		if (!UARI.ActiveMountsRegisterAndLoadFilePathSynchronous(Provider.FilePath))
		{
			AddError(FString::Printf(TEXT("Case %d: could not register the mock AssetProvider '%s'."),
				CaseIndex, *Provider.FilePath));
			Mocks.Abandon();
			return false;
		}

		if (CaseIndex != 0)
		{
			// Unload and wait, so that the load issued below has actual work to do.
			State->NumIssued.fetch_add(1, std::memory_order_relaxed);
			UARI.ActiveMountsUnloadAsync(MountPointNames, [State](bool) { State->Complete(); });
			if (!WaitForCompletions(UARI, State->NumIssued, State->NumCompleted, Deadline))
			{
				AddError(FString::Printf(TEXT("Case %d: the initial unload never completed."), CaseIndex));
				Mocks.Abandon();
				return false;
			}
		}

		State->NumIssued.fetch_add(2, std::memory_order_relaxed);
		if (CaseIndex == 0)
		{
			UARI.ActiveMountsUnloadAsync(MountPointNames, [State](bool) { State->Complete(); });
		}
		else
		{
			UARI.ActiveMountsLoadAsync(MountPointNames, [State](bool) { State->Complete(); });
		}
		UARI.ActiveMountsUnregisterFilePathAsync(Provider.FilePath, bUnloadFirst, [State]() { State->Complete(); });

		if (!WaitForCompletions(UARI, State->NumIssued, State->NumCompleted, Deadline))
		{
			AddError(FString::Printf(
				TEXT("Case %d: only %d of the %d operations called their completion callback after an Unregister was ")
				TEXT("issued while other work for the same AssetProvider was in flight."),
				CaseIndex, State->NumCompleted.load(), State->NumIssued.load()));
			Mocks.Abandon();
			return false;
		}

		// Unregistering removes the provider's MountPoints from the ActiveMountsLoader whether or not the data was
		// unloaded first, so IsLoaded reports false either way.
		for (const FString& MountPointName : Provider.MountPointNames)
		{
			TestFalse(FString::Printf(
				TEXT("Case %d: MountPoint '%s' is loaded after its AssetProvider was unregistered"),
				CaseIndex, *MountPointName),
				UARI.ActiveMountsIsLoaded(MountPointName));
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FActiveMountsProviderLifecycleTest,
	"System.AssetRegistry.ActiveMounts.ProviderLifecycle",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter);

/**
 * Walks a single mock AssetProvider through its whole lifecycle one step at a time, waiting after each step, and
 * checks the state that the stress test cannot check because its operations race with each other.
 */
bool FActiveMountsProviderLifecycleTest::RunTest(const FString& Parameters)
{
	using namespace UE::AssetRegistry::ActiveMountsTest;

	UAssetRegistryImpl* AssetRegistry = GetAssetRegistryForTest(*this);
	if (!AssetRegistry)
	{
		// GetAssetRegistryForTest reported an error if necessary.
		return true;
	}
	UAssetRegistryImpl& UARI = *AssetRegistry;

	FMockProviderScope Mocks(UARI, 1 /* NumProviders */, 2 /* NumMountPointsPerProvider */);
	const FMockProvider& Provider = Mocks[0];
	const TArray<FStringView> MountPointNames = MakeMountPointNameViews(Provider);

	struct FStepState
	{
		std::atomic<int32> NumIssued{ 0 };
		std::atomic<int32> NumCompleted{ 0 };

		void Complete()
		{
			NumCompleted.fetch_add(1, std::memory_order_relaxed);
		}
	};
	TSharedRef<FStepState, ESPMode::ThreadSafe> State = MakeShared<FStepState, ESPMode::ThreadSafe>();

	auto TestMountPointsLoaded = [this, &UARI, &Provider](const TCHAR* StepName, bool bExpectedLoaded)
		{
			for (const FString& MountPointName : Provider.MountPointNames)
			{
				const FString What = FString::Printf(TEXT("%s: MountPoint '%s' is %s"), StepName, *MountPointName,
					bExpectedLoaded ? TEXT("loaded") : TEXT("not loaded"));
				if (bExpectedLoaded)
				{
					TestTrue(What, UARI.ActiveMountsIsLoaded(MountPointName));
				}
				else
				{
					TestFalse(What, UARI.ActiveMountsIsLoaded(MountPointName));
				}
			}
		};

	// An unregistered AssetProvider's MountPoints are unknown to the ActiveMountsLoader, which reports them as
	// not loaded.
	TestMountPointsLoaded(TEXT("Before the first register"), false);

	TestTrue(TEXT("Registering the mock AssetProvider succeeded"),
		UARI.ActiveMountsRegisterAndLoadFilePathSynchronous(Provider.FilePath));
	TestMountPointsLoaded(TEXT("After registering"), true);

	// Registering an already registered AssetProvider is a request to load its MountPoints, not an error.
	TestTrue(TEXT("Registering the mock AssetProvider a second time succeeded"),
		UARI.ActiveMountsRegisterAndLoadFilePathSynchronous(Provider.FilePath));
	TestMountPointsLoaded(TEXT("After registering a second time"), true);

	const double Deadline = FPlatformTime::Seconds() + MaxWaitSeconds;

	State->NumIssued.fetch_add(1, std::memory_order_relaxed);
	UARI.ActiveMountsUnloadAsync(MountPointNames, [State](bool) { State->Complete(); });
	if (!WaitForCompletions(UARI, State->NumIssued, State->NumCompleted, Deadline))
	{
		AddError(TEXT("The unload of the mock AssetProvider's MountPoints never completed."));
		Mocks.Abandon();
		return false;
	}
	TestMountPointsLoaded(TEXT("After unloading"), false);

	// Reloading a mock AssetProvider's MountPoints restores no Assets, because registering it added none, but it does
	// have to take the MountPoints back out of the unloaded state.
	State->NumIssued.fetch_add(1, std::memory_order_relaxed);
	UARI.ActiveMountsLoadAsync(MountPointNames, [State](bool) { State->Complete(); });
	if (!WaitForCompletions(UARI, State->NumIssued, State->NumCompleted, Deadline))
	{
		AddError(TEXT("The reload of the mock AssetProvider's MountPoints never completed."));
		Mocks.Abandon();
		return false;
	}
	TestMountPointsLoaded(TEXT("After reloading"), true);

	// ReportWhenIdle is called immediately when nothing is in progress.
	State->NumIssued.fetch_add(1, std::memory_order_relaxed);
	UARI.ActiveMountsReportWhenIdle([State]() { State->Complete(); });
	TestEqual(TEXT("ReportWhenIdle ran its callback immediately while the system was idle"),
		State->NumCompleted.load(), State->NumIssued.load());
	TestFalse(TEXT("ActiveMounts reports work in progress while idle"), UARI.ActiveMountsIsInProgress());

	UARI.ActiveMountsUnregisterFilePathSynchronous(Provider.FilePath, true /* bUnloadFirst */);
	TestMountPointsLoaded(TEXT("After unregistering"), false);

	// Unregistering an AssetProvider that is not registered is a no-op, not an error.
	UARI.ActiveMountsUnregisterFilePathSynchronous(Provider.FilePath, true /* bUnloadFirst */);
	TestMountPointsLoaded(TEXT("After unregistering a second time"), false);

	// A file path with neither a mock nor a file on disk fails to register, and leaves no trace behind that would
	// block a later operation on the same path.
	const FString MissingFilePath = FPaths::Combine(GetTestDirectory(), TEXT("MissingAssetProvider.bin"));
	TestFalse(TEXT("Registering a file path that does not exist succeeded"),
		UARI.ActiveMountsRegisterAndLoadFilePathSynchronous(MissingFilePath));
	TestFalse(TEXT("Registering a file path that does not exist succeeded on a second attempt"),
		UARI.ActiveMountsRegisterAndLoadFilePathSynchronous(MissingFilePath));

	// The provider can be registered again after all of the above.
	TestTrue(TEXT("Registering the mock AssetProvider after it was unregistered succeeded"),
		UARI.ActiveMountsRegisterAndLoadFilePathSynchronous(Provider.FilePath));
	TestMountPointsLoaded(TEXT("After registering again"), true);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
