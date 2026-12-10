// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GenericPlatform/InputDeviceRegistry.h"

#include "Async/Async.h"
#include "Containers/Array.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTLS.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "Misc/ScopeLock.h"
#include "UObject/NameTypes.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS

// Unit coverage for FInputDeviceRegistry: register/find round-trips, the change-detection semantics
// of the descriptor-changed delegate, remove/re-register behavior, simulated-descriptor priority,
// and a concurrency smoke over the registry lock. The registry is a process-wide singleton, so every
// test uses device ids far above anything a real platform allocates, filters delegate records to
// those ids, and removes everything it registered on the way out.

namespace UE::InputDeviceRegistryTest::Private
{
	// Base offset keeping test ids clear of real devices and of the mapper tests' 900 range. Named
	// RegistryTestDevice (not TestDevice like the sibling suites) because the file-scope
	// using-directives would make same-named helpers ambiguous if these files share a unity blob.
	constexpr int32 RegistryTestDeviceIdBase = 1200;

	FInputDeviceId RegistryTestDevice(int32 Offset)
	{
		return FInputDeviceId::CreateFromInternalId(RegistryTestDeviceIdBase + Offset);
	}

	FInputDeviceDescriptor MakeDescriptor(const FInputDeviceId DeviceId, const FName InputDeviceName, const FName HardwareDeviceIdentifier)
	{
		FInputDeviceDescriptor Descriptor;
		Descriptor.HardwareDeviceHandle     = DeviceId;
		Descriptor.InputDeviceName          = InputDeviceName;
		Descriptor.HardwareDeviceIdentifier = HardwareDeviceIdentifier;
		return Descriptor;
	}

	/**
	 * Removes every tracked device's real and simulated descriptor on destruction, so the persistent
	 * singleton never leaks one test's state into the next (or into a live editor session).
	 */
	struct FScopedRegistryCleanup
	{
		~FScopedRegistryCleanup()
		{
			for (const FInputDeviceId DeviceId : DeviceIds)
			{
				FInputDeviceRegistry::RemoveDevice(DeviceId);
#if !UE_BUILD_SHIPPING
				FInputDeviceRegistry::ClearSimulatedDescriptor(DeviceId);
#endif
			}
		}

		void Track(const FInputDeviceId DeviceId)
		{
			DeviceIds.AddUnique(DeviceId);
		}

		TArray<FInputDeviceId> DeviceIds;
	};

	/**
	 * Scoped subscriber to the singleton's descriptor-changed delegate. Records every broadcast with
	 * the thread it arrived on. Thread-safe so the calling-thread and concurrency tests can record
	 * from workers; queries filter by device so unrelated engine registrations can't perturb assertions.
	 */
	class FScopedDescriptorListener
	{
	public:
		struct FRecord
		{
			FInputDeviceDescriptor Descriptor;
			uint32                 ThreadId = 0;
		};

		FScopedDescriptorListener()
		{
			Handle = FInputDeviceRegistry::OnInputDeviceDescriptorChanged().AddLambda(
				[this](const FInputDeviceDescriptor& NewDescriptor)
				{
					FScopeLock Lock(&RecordsLock);
					Records.Add(FRecord{ NewDescriptor, FPlatformTLS::GetCurrentThreadId() });
				});
		}

		~FScopedDescriptorListener()
		{
			FInputDeviceRegistry::OnInputDeviceDescriptorChanged().Remove(Handle);
		}

		TArray<FRecord> GetRecordsForDevice(const FInputDeviceId DeviceId) const
		{
			FScopeLock Lock(&RecordsLock);
			TArray<FRecord> Result;
			for (const FRecord& Record : Records)
			{
				if (Record.Descriptor.HardwareDeviceHandle == DeviceId)
				{
					Result.Add(Record);
				}
			}
			return Result;
		}

	private:
		mutable FCriticalSection RecordsLock;
		TArray<FRecord>          Records;
		FDelegateHandle          Handle;
	};
}

using namespace UE::InputDeviceRegistryTest::Private;

// RegisterDevice must reject a descriptor whose HardwareDeviceHandle is INPUTDEVICEID_NONE without
// storing anything or notifying listeners - the registry-side half of the invalid-device hardening:
// a rejected descriptor can never become queryable hardware metadata for a device that doesn't exist.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryRejectsInvalidDeviceTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.RejectsInvalidDeviceId",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceRegistryRejectsInvalidDeviceTest::RunTest(const FString& /*Parameters*/)
{
	// Plain (non-regex) matching: regex expected-errors need ICU, which low-level test targets
	// compile out (TestTargetRules bCompileICU=false), silently never matching there.
	AddExpectedErrorPlain(TEXT("RegisterDevice failed: HardwareDeviceHandle is not valid"), EAutomationExpectedErrorFlags::Contains, 1);

	FScopedDescriptorListener Listener;

	TestFalse(TEXT("Registering an invalid device is rejected"),
		FInputDeviceRegistry::RegisterDevice(MakeDescriptor(INPUTDEVICEID_NONE, "RegistryTestInterface", "RegistryTest_Invalid")));

	TestFalse(TEXT("Nothing was stored for the invalid device"), FInputDeviceRegistry::FindDescriptor(INPUTDEVICEID_NONE).IsSet());
	TestEqual(TEXT("No notification fired for the invalid device"), Listener.GetRecordsForDevice(INPUTDEVICEID_NONE).Num(), 0);
	return true;
}

// A successful registration must be observable through FindDescriptor with every field intact, and
// an id that was never registered must read back as an empty optional.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryRoundTripTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.RegisterAndFindRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceRegistryRoundTripTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryCleanup Cleanup;
	const FInputDeviceId Device = RegistryTestDevice(0);
	Cleanup.Track(Device);

	const FInputDeviceDescriptor Descriptor = MakeDescriptor(Device, "RegistryTestInterface", "RegistryTest_Controller");
	TestTrue(TEXT("Registering a valid device succeeds"), FInputDeviceRegistry::RegisterDevice(Descriptor));

	const TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(Device);
	TestTrue(TEXT("The found descriptor matches what was registered"), Found.IsSet() && Found.GetValue() == Descriptor);

	TestFalse(TEXT("An unregistered id reads back empty"), FInputDeviceRegistry::FindDescriptor(RegistryTestDevice(1)).IsSet());
	return true;
}

// The descriptor-changed delegate must fire for a first registration and for any field change, and
// stay silent for an identical re-registration - platforms re-register on every device event, and
// consumers mirroring the registry must not see a stream of no-op records.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryChangeDetectionTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.BroadcastOnlyOnDescriptorChange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceRegistryChangeDetectionTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryCleanup Cleanup;
	FScopedDescriptorListener Listener;
	const FInputDeviceId Device = RegistryTestDevice(2);
	Cleanup.Track(Device);

	const FInputDeviceDescriptor Initial = MakeDescriptor(Device, "RegistryTestInterface", "RegistryTest_Initial");
	TestTrue(TEXT("First registration succeeds"), FInputDeviceRegistry::RegisterDevice(Initial));
	TestEqual(TEXT("First registration notifies"), Listener.GetRecordsForDevice(Device).Num(), 1);

	TestTrue(TEXT("Identical re-registration still reports success"), FInputDeviceRegistry::RegisterDevice(Initial));
	TestEqual(TEXT("Identical re-registration does not notify"), Listener.GetRecordsForDevice(Device).Num(), 1);

	const FInputDeviceDescriptor NewIdentifier = MakeDescriptor(Device, "RegistryTestInterface", "RegistryTest_Replugged");
	TestTrue(TEXT("Re-registration with a new identifier succeeds"), FInputDeviceRegistry::RegisterDevice(NewIdentifier));

	const TArray<FScopedDescriptorListener::FRecord> Records = Listener.GetRecordsForDevice(Device);
	TestEqual(TEXT("Identifier change notifies"), Records.Num(), 2);
	if (Records.Num() == 2)
	{
		TestTrue(TEXT("The notification carries the new descriptor"), Records[1].Descriptor == NewIdentifier);
		TestEqual(TEXT("Fired on the calling thread"), Records[1].ThreadId, FPlatformTLS::GetCurrentThreadId());
	}

	// Change detection is field-wise, so an interface-name-only change must notify too.
	const FInputDeviceDescriptor NewName = MakeDescriptor(Device, "RegistryTestOtherInterface", "RegistryTest_Replugged");
	FInputDeviceRegistry::RegisterDevice(NewName);
	TestEqual(TEXT("Interface-name change notifies"), Listener.GetRecordsForDevice(Device).Num(), 3);

	const TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(Device);
	TestTrue(TEXT("FindDescriptor returns the latest registration"), Found.IsSet() && Found.GetValue() == NewName);
	return true;
}

// RemoveDevice must drop the stored descriptor without notifying listeners (retirement is not a
// descriptor change), tolerate ids that were never registered, and reset change detection so a
// re-registration of the identical descriptor broadcasts as a first registration again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryRemoveDeviceTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.RemoveDeviceSemantics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceRegistryRemoveDeviceTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryCleanup Cleanup;
	FScopedDescriptorListener Listener;
	const FInputDeviceId Device = RegistryTestDevice(3);
	Cleanup.Track(Device);

	const FInputDeviceDescriptor Descriptor = MakeDescriptor(Device, "RegistryTestInterface", "RegistryTest_Removable");
	FInputDeviceRegistry::RegisterDevice(Descriptor);
	TestEqual(TEXT("Registration notified"), Listener.GetRecordsForDevice(Device).Num(), 1);

	FInputDeviceRegistry::RemoveDevice(Device);
	TestFalse(TEXT("The removed device reads back empty"), FInputDeviceRegistry::FindDescriptor(Device).IsSet());
	TestEqual(TEXT("Removal does not notify"), Listener.GetRecordsForDevice(Device).Num(), 1);

	// Removing an id that was never registered must be a safe no-op.
	FInputDeviceRegistry::RemoveDevice(RegistryTestDevice(4));

	FInputDeviceRegistry::RegisterDevice(Descriptor);
	TestEqual(TEXT("Re-registering after removal counts as a change again"), Listener.GetRecordsForDevice(Device).Num(), 2);
	return true;
}

// The broadcast happens after the new descriptor is committed and the write lock released, so a
// handler may re-query the registry (read lock) and even register another device (write lock)
// without deadlocking - the "handlers may safely call back into the registry" contract from the
// delegate's documentation. A regression to broadcast-under-lock hangs this test.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryReentrancyTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.BroadcastAfterCommitAllowsReentrancy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceRegistryReentrancyTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryCleanup Cleanup;
	const FInputDeviceId DeviceA = RegistryTestDevice(5);
	const FInputDeviceId DeviceB = RegistryTestDevice(6);
	Cleanup.Track(DeviceA);
	Cleanup.Track(DeviceB);

	const FInputDeviceDescriptor DescriptorA = MakeDescriptor(DeviceA, "RegistryTestInterface", "RegistryTest_Outer");
	const FInputDeviceDescriptor DescriptorB = MakeDescriptor(DeviceB, "RegistryTestInterface", "RegistryTest_Inner");

	TOptional<FInputDeviceDescriptor> SeenInsideHandler;
	bool bInnerRegisterSucceeded = false;
	const FDelegateHandle Handle = FInputDeviceRegistry::OnInputDeviceDescriptorChanged().AddLambda(
		[&SeenInsideHandler, &bInnerRegisterSucceeded, DeviceA, DescriptorB](const FInputDeviceDescriptor& NewDescriptor)
		{
			// DeviceB's nested broadcast re-enters this handler; only react to the outer device.
			if (NewDescriptor.HardwareDeviceHandle != DeviceA)
			{
				return;
			}
			SeenInsideHandler = FInputDeviceRegistry::FindDescriptor(DeviceA);
			bInnerRegisterSucceeded = FInputDeviceRegistry::RegisterDevice(DescriptorB);
		});

	FInputDeviceRegistry::RegisterDevice(DescriptorA);
	FInputDeviceRegistry::OnInputDeviceDescriptorChanged().Remove(Handle);

	TestTrue(TEXT("The handler observed the committed descriptor"), SeenInsideHandler.IsSet() && SeenInsideHandler.GetValue() == DescriptorA);
	TestTrue(TEXT("Registering from inside the handler succeeded"), bInnerRegisterSucceeded);

	const TOptional<FInputDeviceDescriptor> FoundB = FInputDeviceRegistry::FindDescriptor(DeviceB);
	TestTrue(TEXT("The re-entrant registration is stored"), FoundB.IsSet() && FoundB.GetValue() == DescriptorB);
	return true;
}

#if !UE_BUILD_SHIPPING

// A simulated descriptor must win FindDescriptor over the real registration, must not fire the
// descriptor-changed delegate (it never touches the real registry), and clearing it must restore
// the real descriptor.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistrySimulatedOverrideTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.SimulatedDescriptorOverridesAndRestores",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceRegistrySimulatedOverrideTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryCleanup Cleanup;
	FScopedDescriptorListener Listener;
	const FInputDeviceId Device = RegistryTestDevice(7);
	Cleanup.Track(Device);

	const FInputDeviceDescriptor Real      = MakeDescriptor(Device, "RegistryTestInterface", "RegistryTest_Real");
	const FInputDeviceDescriptor Simulated = MakeDescriptor(Device, "RegistryTestSimulated", "RegistryTest_Simulated");

	FInputDeviceRegistry::RegisterDevice(Real);
	FInputDeviceRegistry::SetSimulatedDescriptor(Device, Simulated);

	TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(Device);
	TestTrue(TEXT("The simulated descriptor shadows the real one"), Found.IsSet() && Found.GetValue() == Simulated);
	TestEqual(TEXT("Simulating did not fire the changed delegate"), Listener.GetRecordsForDevice(Device).Num(), 1);

	FInputDeviceRegistry::ClearSimulatedDescriptor(Device);
	Found = FInputDeviceRegistry::FindDescriptor(Device);
	TestTrue(TEXT("Clearing the simulation restores the real descriptor"), Found.IsSet() && Found.GetValue() == Real);
	return true;
}

// Simulated descriptors live outside the real registry: they resolve for ids with no real
// registration, survive RemoveDevice, and ClearAllSimulatedDescriptors drops every one of them.
// ProgramContext only: ClearAllSimulatedDescriptors is process-wide, so in an editor or client it
// would also wipe simulated descriptors that a live session set up.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistrySimulatedIndependenceTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.SimulatedDescriptorIndependentOfRealRegistry",
	EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceRegistrySimulatedIndependenceTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryCleanup Cleanup;
	const FInputDeviceId StandaloneDevice = RegistryTestDevice(8);
	const FInputDeviceId ShadowedDevice   = RegistryTestDevice(9);
	Cleanup.Track(StandaloneDevice);
	Cleanup.Track(ShadowedDevice);

	const FInputDeviceDescriptor StandaloneSimulated = MakeDescriptor(StandaloneDevice, "RegistryTestSimulated", "RegistryTest_Standalone");
	const FInputDeviceDescriptor ShadowedReal        = MakeDescriptor(ShadowedDevice, "RegistryTestInterface", "RegistryTest_ShadowedReal");
	const FInputDeviceDescriptor ShadowedSimulated   = MakeDescriptor(ShadowedDevice, "RegistryTestSimulated", "RegistryTest_ShadowedSim");

	FInputDeviceRegistry::SetSimulatedDescriptor(StandaloneDevice, StandaloneSimulated);
	TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(StandaloneDevice);
	TestTrue(TEXT("A simulated descriptor resolves without any real registration"), Found.IsSet() && Found.GetValue() == StandaloneSimulated);

	FInputDeviceRegistry::RegisterDevice(ShadowedReal);
	FInputDeviceRegistry::SetSimulatedDescriptor(ShadowedDevice, ShadowedSimulated);
	FInputDeviceRegistry::RemoveDevice(ShadowedDevice);
	Found = FInputDeviceRegistry::FindDescriptor(ShadowedDevice);
	TestTrue(TEXT("The simulation survives removal of the real descriptor"), Found.IsSet() && Found.GetValue() == ShadowedSimulated);

	FInputDeviceRegistry::ClearAllSimulatedDescriptors();
	TestFalse(TEXT("ClearAll drops the standalone simulation"), FInputDeviceRegistry::FindDescriptor(StandaloneDevice).IsSet());
	TestFalse(TEXT("ClearAll drops the shadowing simulation"), FInputDeviceRegistry::FindDescriptor(ShadowedDevice).IsSet());
	return true;
}

#endif // !UE_BUILD_SHIPPING

// From a worker thread the delegate must fire on THAT thread - descriptor changes are delivered
// in-band on whichever thread registered the device, and game-thread work is the subscriber's
// problem, exactly as the delegate's documentation states.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryCallingThreadTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.BroadcastFiresOnCallingThread",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceRegistryCallingThreadTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryCleanup Cleanup;
	FScopedDescriptorListener Listener;
	const FInputDeviceId Device = RegistryTestDevice(10);
	Cleanup.Track(Device);

	uint32 WorkerThreadId = 0;
	Async(EAsyncExecution::Thread, [&WorkerThreadId, Device]()
	{
		WorkerThreadId = FPlatformTLS::GetCurrentThreadId();
		FInputDeviceRegistry::RegisterDevice(MakeDescriptor(Device, "RegistryTestInterface", "RegistryTest_Worker"));
	}).Wait();

	const TArray<FScopedDescriptorListener::FRecord> Records = Listener.GetRecordsForDevice(Device);
	TestEqual(TEXT("One notification for the worker-thread registration"), Records.Num(), 1);
	if (Records.Num() == 1)
	{
		TestEqual(TEXT("Fired on the worker thread"), Records[0].ThreadId, WorkerThreadId);
		TestNotEqual(TEXT("Not marshalled to this thread"), Records[0].ThreadId, FPlatformTLS::GetCurrentThreadId());
	}
	return true;
}

// Concurrency smoke over the registry's RWLock: two writers registering disjoint device ranges
// (plus one contended device) while two readers hammer FindDescriptor. Broadcasts happen outside
// the lock, so cross-thread notification ORDER is unspecified - the asserts stick to final-state
// consistency and to every notification carrying one writer's complete descriptor (the payload is
// the registered value by copy, so a torn mix of the two writers' fields means a real race). The
// real assertion is that this doesn't crash or corrupt under TSan/ASan/stress.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryConcurrencySmokeTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.ConcurrentRegisterAndFindSmoke",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceRegistryConcurrencySmokeTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryCleanup Cleanup;
	FScopedDescriptorListener Listener;

	constexpr int32 IterationCount   = 200;
	constexpr int32 DevicesPerWriter = 10;
	const FInputDeviceId ContendedDevice = RegistryTestDevice(50);
	Cleanup.Track(ContendedDevice);
	for (int32 DeviceOffset = 0; DeviceOffset < DevicesPerWriter; ++DeviceOffset)
	{
		Cleanup.Track(RegistryTestDevice(20 + DeviceOffset));
		Cleanup.Track(RegistryTestDevice(30 + DeviceOffset));
	}

	const FInputDeviceDescriptor ContendedByA = MakeDescriptor(ContendedDevice, "RegistryTestWriterA", "RegistryTest_Contended");
	const FInputDeviceDescriptor ContendedByB = MakeDescriptor(ContendedDevice, "RegistryTestWriterB", "RegistryTest_Contended");

	// Writers hold until both readers are running, so reads are guaranteed to overlap the writes.
	constexpr int32 ReaderCount = 2;
	std::atomic<int32> ReadersStarted{ 0 };
	std::atomic<bool> bWritersDone{ false };
	auto WaitForReaders = [&ReadersStarted]()
	{
		while (ReadersStarted.load(std::memory_order_acquire) < ReaderCount)
		{
			FPlatformProcess::Yield();
		}
	};

	TFuture<void> WriterA = Async(EAsyncExecution::Thread, [&WaitForReaders, ContendedByA]()
	{
		WaitForReaders();
		for (int32 Iteration = 0; Iteration < IterationCount; ++Iteration)
		{
			FInputDeviceRegistry::RegisterDevice(MakeDescriptor(RegistryTestDevice(20 + (Iteration % DevicesPerWriter)), "RegistryTestWriterA", "RegistryTest_ExclusiveA"));
			FInputDeviceRegistry::RegisterDevice(ContendedByA);
		}
	});

	TFuture<void> WriterB = Async(EAsyncExecution::Thread, [&WaitForReaders, ContendedByB]()
	{
		WaitForReaders();
		for (int32 Iteration = 0; Iteration < IterationCount; ++Iteration)
		{
			FInputDeviceRegistry::RegisterDevice(MakeDescriptor(RegistryTestDevice(30 + (Iteration % DevicesPerWriter)), "RegistryTestWriterB", "RegistryTest_ExclusiveB"));
			FInputDeviceRegistry::RegisterDevice(ContendedByB);
		}
	});

	auto ReaderBody = [&ReadersStarted, &bWritersDone, ContendedDevice]()
	{
		ReadersStarted.fetch_add(1, std::memory_order_release);
		while (!bWritersDone.load(std::memory_order_relaxed))
		{
			FInputDeviceRegistry::FindDescriptor(ContendedDevice);
			FInputDeviceRegistry::FindDescriptor(RegistryTestDevice(20));
			FInputDeviceRegistry::FindDescriptor(RegistryTestDevice(30));
		}
	};
	TFuture<void> ReaderA = Async(EAsyncExecution::Thread, ReaderBody);
	TFuture<void> ReaderB = Async(EAsyncExecution::Thread, ReaderBody);

	WriterA.Wait();
	WriterB.Wait();
	bWritersDone.store(true, std::memory_order_relaxed);
	ReaderA.Wait();
	ReaderB.Wait();

	// Final consistency: every device a writer owned exclusively ends on that writer's descriptor.
	for (int32 DeviceOffset = 0; DeviceOffset < DevicesPerWriter; ++DeviceOffset)
	{
		const TOptional<FInputDeviceDescriptor> FoundA = FInputDeviceRegistry::FindDescriptor(RegistryTestDevice(20 + DeviceOffset));
		TestTrue(TEXT("Writer A's device holds writer A's descriptor"),
			FoundA.IsSet() && FoundA.GetValue() == MakeDescriptor(RegistryTestDevice(20 + DeviceOffset), "RegistryTestWriterA", "RegistryTest_ExclusiveA"));

		const TOptional<FInputDeviceDescriptor> FoundB = FInputDeviceRegistry::FindDescriptor(RegistryTestDevice(30 + DeviceOffset));
		TestTrue(TEXT("Writer B's device holds writer B's descriptor"),
			FoundB.IsSet() && FoundB.GetValue() == MakeDescriptor(RegistryTestDevice(30 + DeviceOffset), "RegistryTestWriterB", "RegistryTest_ExclusiveB"));
	}

	// The contended device ends holding one writer's descriptor in full - anything else is a torn write.
	const TOptional<FInputDeviceDescriptor> FoundContended = FInputDeviceRegistry::FindDescriptor(ContendedDevice);
	TestTrue(TEXT("The contended device holds one of the writers' descriptors"),
		FoundContended.IsSet() && (FoundContended.GetValue() == ContendedByA || FoundContended.GetValue() == ContendedByB));

	const TArray<FScopedDescriptorListener::FRecord> ContendedRecords = Listener.GetRecordsForDevice(ContendedDevice);
	TestTrue(TEXT("The contended device produced notifications"), ContendedRecords.Num() > 0);

	int32 TornRecordCount = 0;
	for (const FScopedDescriptorListener::FRecord& Record : ContendedRecords)
	{
		if (Record.Descriptor != ContendedByA && Record.Descriptor != ContendedByB)
		{
			++TornRecordCount;
		}
	}
	TestEqual(TEXT("No notification carried a torn descriptor"), TornRecordCount, 0);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
