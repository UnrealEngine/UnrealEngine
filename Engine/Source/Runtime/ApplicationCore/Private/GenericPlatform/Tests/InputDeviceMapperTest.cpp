// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"

#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Array.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTLS.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeLock.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS

// Unit coverage for IPlatformInputDeviceMapper's device-mapping state: mapping/remapping/connection
// semantics, rejection of invalid device ids, the immediate (calling-thread) mapping-change delegate,
// and a concurrency smoke over the DeviceMappingLock. Tests construct their own
// FGenericPlatformInputDeviceMapper instances, so mapping state never touches the process-wide
// platform mapper - but the mapping-change delegates are STATIC and shared with it, so every test
// uses device/user ids far above anything a real platform allocates and filters its assertions to
// those ids.

namespace UE::InputDeviceMapperTest::Private
{
	// Base offsets keeping test ids clear of real devices/users (real ids are small and sequential).
	constexpr int32 TestDeviceIdBase = 900;
	constexpr int32 TestUserIdBase   = 40;

	FInputDeviceId TestDevice(int32 Offset)
	{
		return FInputDeviceId::CreateFromInternalId(TestDeviceIdBase + Offset);
	}

	FPlatformUserId TestUser(int32 Offset)
	{
		return FPlatformUserId::CreateFromInternalId(TestUserIdBase + Offset);
	}

	/**
	 * Scoped subscriber to the static immediate mapping-change delegate. Records every broadcast with
	 * the thread it arrived on. Thread-safe so the calling-thread and concurrency tests can record from
	 * workers; queries filter by device so unrelated engine mapper traffic can't perturb assertions.
	 */
	class FScopedImmediateListener
	{
	public:
		struct FRecord
		{
			FInputDeviceId              InputDevice;
			FPlatformUserId             NewPlatformUser;
			FPlatformUserId             OldPlatformUser;
			EInputDeviceConnectionState ConnectionState = EInputDeviceConnectionState::Unknown;
			uint32                      ThreadId        = 0;
		};

		explicit FScopedImmediateListener(IPlatformInputDeviceMapper& InMapper)
			: Mapper(InMapper)
		{
			Handle = Mapper.GetOnInputDeviceMappingChangedImmediate().AddLambda(
				[this](FInputDeviceId InputDevice, FPlatformUserId NewPlatformUser, FPlatformUserId OldPlatformUser, EInputDeviceConnectionState ConnectionState)
				{
					FScopeLock Lock(&RecordsLock);
					Records.Add(FRecord{ InputDevice, NewPlatformUser, OldPlatformUser, ConnectionState, FPlatformTLS::GetCurrentThreadId() });
				});
		}

		~FScopedImmediateListener()
		{
			Mapper.GetOnInputDeviceMappingChangedImmediate().Remove(Handle);
		}

		TArray<FRecord> GetRecordsForDevice(FInputDeviceId InputDevice) const
		{
			FScopeLock Lock(&RecordsLock);
			TArray<FRecord> Result;
			for (const FRecord& Record : Records)
			{
				if (Record.InputDevice == InputDevice)
				{
					Result.Add(Record);
				}
			}
			return Result;
		}

	private:
		IPlatformInputDeviceMapper& Mapper;
		mutable FCriticalSection    RecordsLock;
		TArray<FRecord>             Records;
		FDelegateHandle             Handle;
	};
}

using namespace UE::InputDeviceMapperTest::Private;

// Every Internal_ mutator must reject INPUTDEVICEID_NONE without touching state or notifying
// immediate listeners. This is the mapper-side half of the invalid-user hardening: a rejected
// device can never introduce a NONE mapping that input routing would later resolve users from.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperRejectsInvalidDeviceTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.RejectsInvalidDeviceId",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceMapperRejectsInvalidDeviceTest::RunTest(const FString& /*Parameters*/)
{
	// Plain (non-regex) matching: regex expected-errors need ICU, which low-level test targets
	// compile out (TestTargetRules bCompileICU=false), silently never matching there.
	AddExpectedErrorPlain(TEXT("was called with an invalid DeviceId"), EAutomationExpectedErrorFlags::Contains, 3);

	FGenericPlatformInputDeviceMapper Mapper(/*bUsingControllerIdAsUserId*/ true, /*bShouldBroadcastLegacyDelegates*/ false);
	FScopedImmediateListener Listener(Mapper);

	TestFalse(TEXT("Mapping an invalid device is rejected"), Mapper.Internal_MapInputDeviceToUser(INPUTDEVICEID_NONE, TestUser(0), EInputDeviceConnectionState::Connected));
	TestFalse(TEXT("Remapping an invalid device is rejected"), Mapper.Internal_ChangeInputDeviceUserMapping(INPUTDEVICEID_NONE, TestUser(1), TestUser(0)));
	TestFalse(TEXT("Changing connection state of an invalid device is rejected"), Mapper.Internal_SetInputDeviceConnectionState(INPUTDEVICEID_NONE, EInputDeviceConnectionState::Connected));

	TestEqual(TEXT("Invalid device reads back as Invalid state"), Mapper.GetInputDeviceConnectionState(INPUTDEVICEID_NONE), EInputDeviceConnectionState::Invalid);
	TestEqual(TEXT("No immediate notification fired for the invalid device"), Listener.GetRecordsForDevice(INPUTDEVICEID_NONE).Num(), 0);
	return true;
}

// A successful map must be observable through every read path, and the primary device for a user is
// the lowest mapped device id.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperMapReflectsInQueriesTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.MapReflectsInQueries",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceMapperMapReflectsInQueriesTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);

	TestTrue(TEXT("Mapping a valid device succeeds"), Mapper.Internal_MapInputDeviceToUser(TestDevice(1), TestUser(1), EInputDeviceConnectionState::Connected));

	TestEqual(TEXT("GetUserForInputDevice returns the mapped user"), Mapper.GetUserForInputDevice(TestDevice(1)), TestUser(1));
	TestEqual(TEXT("GetInputDeviceConnectionState returns Connected"), Mapper.GetInputDeviceConnectionState(TestDevice(1)), EInputDeviceConnectionState::Connected);
	TestEqual(TEXT("GetPrimaryInputDeviceForUser returns the device"), Mapper.GetPrimaryInputDeviceForUser(TestUser(1)), TestDevice(1));

	TArray<FInputDeviceId> UserDevices;
	TestEqual(TEXT("One device mapped to the user"), Mapper.GetAllInputDevicesForUser(TestUser(1), UserDevices), 1);
	TestTrue(TEXT("The user's device list holds the device"), UserDevices.Contains(TestDevice(1)));

	TArray<FInputDeviceId> ConnectedDevices;
	Mapper.GetAllConnectedInputDevices(ConnectedDevices);
	TestTrue(TEXT("Connected device list holds the device"), ConnectedDevices.Contains(TestDevice(1)));

	TArray<FPlatformUserId> ActiveUsers;
	Mapper.GetAllActiveUsers(ActiveUsers);
	TestTrue(TEXT("Active user list holds the user"), ActiveUsers.Contains(TestUser(1)));

	// A second, higher device on the same user must not displace the primary.
	TestTrue(TEXT("Mapping a second device succeeds"), Mapper.Internal_MapInputDeviceToUser(TestDevice(2), TestUser(1), EInputDeviceConnectionState::Connected));
	TestEqual(TEXT("Two devices mapped to the user"), Mapper.GetAllInputDevicesForUser(TestUser(1), UserDevices), 2);
	TestEqual(TEXT("Primary device stays the lowest id"), Mapper.GetPrimaryInputDeviceForUser(TestUser(1)), TestDevice(1));
	return true;
}

// Disconnecting must flag the device Disconnected while KEEPING its user mapping - late events from a
// disconnecting device still resolve to the user who held it (the send-time-user contract the async
// input pipeline depends on). Also pins the same-state early-out.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperDisconnectKeepsOwnerTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.DisconnectKeepsOwner",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceMapperDisconnectKeepsOwnerTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	Mapper.Internal_MapInputDeviceToUser(TestDevice(3), TestUser(2), EInputDeviceConnectionState::Connected);

	FScopedImmediateListener Listener(Mapper);
	TestTrue(TEXT("Disconnecting the device succeeds"), Mapper.Internal_SetInputDeviceConnectionState(TestDevice(3), EInputDeviceConnectionState::Disconnected));

	TestEqual(TEXT("Owner survives the disconnect"), Mapper.GetUserForInputDevice(TestDevice(3)), TestUser(2));
	TestEqual(TEXT("State reads Disconnected"), Mapper.GetInputDeviceConnectionState(TestDevice(3)), EInputDeviceConnectionState::Disconnected);

	TArray<FInputDeviceId> ConnectedDevices;
	Mapper.GetAllConnectedInputDevicesForUser(TestUser(2), ConnectedDevices);
	TestEqual(TEXT("Disconnected device is not in the connected list"), ConnectedDevices.Num(), 0);

	TArray<FInputDeviceId> AllDevices;
	TestEqual(TEXT("Disconnected device is still mapped"), Mapper.GetAllInputDevicesForUser(TestUser(2), AllDevices), 1);

	TestFalse(TEXT("Setting the same state again is a no-op"), Mapper.Internal_SetInputDeviceConnectionState(TestDevice(3), EInputDeviceConnectionState::Disconnected));

	const TArray<FScopedImmediateListener::FRecord> Records = Listener.GetRecordsForDevice(TestDevice(3));
	TestEqual(TEXT("Exactly one immediate notification for the disconnect"), Records.Num(), 1);
	if (Records.Num() == 1)
	{
		TestEqual(TEXT("Notification keeps the owner"), Records[0].NewPlatformUser, TestUser(2));
		TestEqual(TEXT("Notification carries the Disconnected state"), Records[0].ConnectionState, EInputDeviceConnectionState::Disconnected);
	}
	return true;
}

// Setting a connection state on a valid-but-unmapped device maps it to the platform's unpaired user
// (PLATFORMUSERID_NONE on the generic mapper). Pins the behavior that produced the iOS
// invalid-user events: platform code that loses track of a device's user still lands here rather
// than being rejected, so downstream consumers must tolerate NONE owners.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperUnmappedStateChangeTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.UnmappedStateChangeMapsToUnpaired",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceMapperUnmappedStateChangeTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);

	TestTrue(TEXT("State change on an unmapped valid device succeeds"), Mapper.Internal_SetInputDeviceConnectionState(TestDevice(4), EInputDeviceConnectionState::Connected));
	TestEqual(TEXT("Device is mapped to the unpaired user (NONE on the generic mapper)"), Mapper.GetUserForInputDevice(TestDevice(4)), Mapper.GetUserForUnpairedInputDevices());
	TestEqual(TEXT("State reads Connected"), Mapper.GetInputDeviceConnectionState(TestDevice(4)), EInputDeviceConnectionState::Connected);

	TArray<FPlatformUserId> ActiveUsers;
	Mapper.GetAllActiveUsers(ActiveUsers);
	TestFalse(TEXT("The invalid unpaired owner is not an active user"), ActiveUsers.Contains(PLATFORMUSERID_NONE));
	return true;
}

// Pairing-change semantics: unmapped devices are rejected; a same-user change is a no-op; a stale
// OldUserId leaves the mapping untouched (and must not notify immediate listeners, whose mirrored
// view would otherwise diverge from the table); a correct change moves the device.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperPairingChangeTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.PairingChangeSemantics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceMapperPairingChangeTest::RunTest(const FString& /*Parameters*/)
{
	// Plain matching - see RejectsInvalidDeviceId for why not the regex variant.
	AddExpectedErrorPlain(TEXT("is not mapped"), EAutomationExpectedErrorFlags::Contains, 1);

	FGenericPlatformInputDeviceMapper Mapper(true, false);
	Mapper.Internal_MapInputDeviceToUser(TestDevice(5), TestUser(3), EInputDeviceConnectionState::Connected);

	FScopedImmediateListener Listener(Mapper);

	TestFalse(TEXT("Remapping an unmapped device is rejected"), Mapper.Internal_ChangeInputDeviceUserMapping(TestDevice(6), TestUser(4), TestUser(3)));
	TestFalse(TEXT("Remapping to the same user is a no-op"), Mapper.Internal_ChangeInputDeviceUserMapping(TestDevice(5), TestUser(3), TestUser(3)));

	// Stale OldUserId: the call reports success (pre-existing contract) but the mapping is untouched.
	TestTrue(TEXT("Remap with a stale old user reports success"), Mapper.Internal_ChangeInputDeviceUserMapping(TestDevice(5), TestUser(5), TestUser(4)));
	TestEqual(TEXT("Mapping unchanged after stale-old-user remap"), Mapper.GetUserForInputDevice(TestDevice(5)), TestUser(3));
	TestEqual(TEXT("No immediate notification for a remap that changed nothing"), Listener.GetRecordsForDevice(TestDevice(5)).Num(), 0);

	TestTrue(TEXT("Remap with the correct old user succeeds"), Mapper.Internal_ChangeInputDeviceUserMapping(TestDevice(5), TestUser(4), TestUser(3)));
	TestEqual(TEXT("Device moved to the new user"), Mapper.GetUserForInputDevice(TestDevice(5)), TestUser(4));

	const TArray<FScopedImmediateListener::FRecord> Records = Listener.GetRecordsForDevice(TestDevice(5));
	TestEqual(TEXT("Exactly one immediate notification for the real remap"), Records.Num(), 1);
	if (Records.Num() == 1)
	{
		TestEqual(TEXT("Notification carries the new user"), Records[0].NewPlatformUser, TestUser(4));
		TestEqual(TEXT("Notification carries the old user"), Records[0].OldPlatformUser, TestUser(3));
		TestEqual(TEXT("Notification carries the current connection state"), Records[0].ConnectionState, EInputDeviceConnectionState::Connected);
	}
	return true;
}

// The immediate delegate fires synchronously within the mutating call, on the calling thread, with
// the previous owner as OldPlatformUser (NONE for a first-time map).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperImmediatePayloadTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.ImmediateDelegatePayload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceMapperImmediatePayloadTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	FScopedImmediateListener Listener(Mapper);

	Mapper.Internal_MapInputDeviceToUser(TestDevice(7), TestUser(5), EInputDeviceConnectionState::Connected);

	TArray<FScopedImmediateListener::FRecord> Records = Listener.GetRecordsForDevice(TestDevice(7));
	TestEqual(TEXT("Notification arrived before the mutating call returned"), Records.Num(), 1);
	if (Records.Num() == 1)
	{
		TestEqual(TEXT("New user matches"), Records[0].NewPlatformUser, TestUser(5));
		TestEqual(TEXT("Old user is NONE for a first-time map"), Records[0].OldPlatformUser, PLATFORMUSERID_NONE);
		TestEqual(TEXT("Fired on the calling thread"), Records[0].ThreadId, FPlatformTLS::GetCurrentThreadId());
	}

	// Re-mapping the same device to a new user reports the previous owner.
	Mapper.Internal_MapInputDeviceToUser(TestDevice(7), TestUser(6), EInputDeviceConnectionState::Connected);
	Records = Listener.GetRecordsForDevice(TestDevice(7));
	TestEqual(TEXT("Second notification arrived"), Records.Num(), 2);
	if (Records.Num() == 2)
	{
		TestEqual(TEXT("Old user is the previous owner on a re-map"), Records[1].OldPlatformUser, TestUser(5));
	}
	return true;
}

// A redundant re-map (same user, same connection state) must not notify immediate listeners:
// platforms re-map on every connection event, and consumers mirroring the table would otherwise
// see a stream of no-op records. A change to either field still notifies.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperImmediateNoOpMapTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.ImmediateDelegateSkipsNoOpMap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceMapperImmediateNoOpMapTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	FScopedImmediateListener Listener(Mapper);

	Mapper.Internal_MapInputDeviceToUser(TestDevice(9), TestUser(9), EInputDeviceConnectionState::Connected);
	TestEqual(TEXT("First map notifies"), Listener.GetRecordsForDevice(TestDevice(9)).Num(), 1);

	Mapper.Internal_MapInputDeviceToUser(TestDevice(9), TestUser(9), EInputDeviceConnectionState::Connected);
	TestEqual(TEXT("Identical re-map does not notify"), Listener.GetRecordsForDevice(TestDevice(9)).Num(), 1);

	Mapper.Internal_MapInputDeviceToUser(TestDevice(9), TestUser(9), EInputDeviceConnectionState::Disconnected);
	TestEqual(TEXT("State-only change still notifies"), Listener.GetRecordsForDevice(TestDevice(9)).Num(), 2);
	return true;
}

// From a worker thread the immediate delegate must fire on THAT thread - this is the property the
// async input pipeline uses to enqueue mapping changes in-band with the same thread's input events.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperImmediateCallingThreadTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.ImmediateDelegateFiresOnCallingThread",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceMapperImmediateCallingThreadTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	FScopedImmediateListener Listener(Mapper);

	uint32 WorkerThreadId = 0;
	Async(EAsyncExecution::Thread, [&Mapper, &WorkerThreadId]()
	{
		WorkerThreadId = FPlatformTLS::GetCurrentThreadId();
		Mapper.Internal_MapInputDeviceToUser(TestDevice(8), TestUser(6), EInputDeviceConnectionState::Connected);
	}).Wait();

	const TArray<FScopedImmediateListener::FRecord> Records = Listener.GetRecordsForDevice(TestDevice(8));
	TestEqual(TEXT("One notification for the worker-thread map"), Records.Num(), 1);
	if (Records.Num() == 1)
	{
		TestEqual(TEXT("Fired on the worker thread"), Records[0].ThreadId, WorkerThreadId);
		TestNotEqual(TEXT("Not marshalled to this thread"), Records[0].ThreadId, FPlatformTLS::GetCurrentThreadId());
	}

	// The map above also deferred the game-thread connection-change broadcast as a task; flush it so
	// it doesn't fire after this test's mapper is destroyed.
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	return true;
}

// Concurrency smoke over DeviceMappingLock: two writers mutating disjoint device ranges (plus one
// contended device) while two readers hammer every query path. Asserts final-state consistency plus
// the immediate delegate's in-order guarantee (broadcast under the mapping lock, so the last
// notification for a device names its final owner); the real assertion is that this doesn't crash
// or corrupt under TSan/ASan/stress, which the unguarded TMap could.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperConcurrencySmokeTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.ConcurrentMapAndReadSmoke",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputDeviceMapperConcurrencySmokeTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	FScopedImmediateListener Listener(Mapper);

	constexpr int32 IterationCount   = 200;
	constexpr int32 DevicesPerWriter = 10;
	const FInputDeviceId ContendedDevice = TestDevice(50);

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

	TFuture<void> WriterA = Async(EAsyncExecution::Thread, [&Mapper, &WaitForReaders, ContendedDevice]()
	{
		WaitForReaders();
		for (int32 Iteration = 0; Iteration < IterationCount; ++Iteration)
		{
			const FInputDeviceId Device = TestDevice(20 + (Iteration % DevicesPerWriter));
			Mapper.Internal_MapInputDeviceToUser(Device, TestUser(7), EInputDeviceConnectionState::Connected);
			Mapper.Internal_MapInputDeviceToUser(ContendedDevice, TestUser(7), EInputDeviceConnectionState::Connected);
		}
	});

	TFuture<void> WriterB = Async(EAsyncExecution::Thread, [&Mapper, &WaitForReaders, ContendedDevice]()
	{
		WaitForReaders();
		for (int32 Iteration = 0; Iteration < IterationCount; ++Iteration)
		{
			const FInputDeviceId Device = TestDevice(30 + (Iteration % DevicesPerWriter));
			Mapper.Internal_MapInputDeviceToUser(Device, TestUser(8), EInputDeviceConnectionState::Connected);
			Mapper.Internal_SetInputDeviceConnectionState(Device, (Iteration % 2 == 0) ? EInputDeviceConnectionState::Disconnected : EInputDeviceConnectionState::Connected);
			Mapper.Internal_MapInputDeviceToUser(ContendedDevice, TestUser(8), EInputDeviceConnectionState::Connected);
		}
	});

	auto ReaderBody = [&Mapper, &ReadersStarted, &bWritersDone, ContendedDevice]()
	{
		ReadersStarted.fetch_add(1, std::memory_order_release);
		TArray<FInputDeviceId> Devices;
		while (!bWritersDone.load(std::memory_order_relaxed))
		{
			Mapper.GetAllInputDevices(Devices);
			Mapper.GetAllConnectedInputDevices(Devices);
			Mapper.GetUserForInputDevice(ContendedDevice);
			Mapper.GetPrimaryInputDeviceForUser(TestUser(7));
			Mapper.GetInputDeviceConnectionState(ContendedDevice);
		}
	};
	TFuture<void> ReaderA = Async(EAsyncExecution::Thread, ReaderBody);
	TFuture<void> ReaderB = Async(EAsyncExecution::Thread, ReaderBody);

	WriterA.Wait();
	WriterB.Wait();
	bWritersDone.store(true, std::memory_order_relaxed);
	ReaderA.Wait();
	ReaderB.Wait();

	// Final consistency: every device each writer owned exclusively ends on that writer's user.
	for (int32 DeviceOffset = 0; DeviceOffset < DevicesPerWriter; ++DeviceOffset)
	{
		TestEqual(TEXT("Writer A device ends on writer A's user"), Mapper.GetUserForInputDevice(TestDevice(20 + DeviceOffset)), TestUser(7));
		TestEqual(TEXT("Writer B device ends on writer B's user"), Mapper.GetUserForInputDevice(TestDevice(30 + DeviceOffset)), TestUser(8));
	}

	// The contended device ends on one of the two writers' users - anything else means a torn write.
	const FPlatformUserId ContendedOwner = Mapper.GetUserForInputDevice(ContendedDevice);
	TestTrue(TEXT("Contended device owner is one of the writers' users"), ContendedOwner == TestUser(7) || ContendedOwner == TestUser(8));

	// In-order delivery: broadcasts happen under the mapping lock, so the last notification for the
	// contended device must name the owner the table ended on. Broadcast-outside-the-lock would let
	// the two writers' notifications swap and this assert becomes racy - that's the regression this pins.
	const TArray<FScopedImmediateListener::FRecord> ContendedRecords = Listener.GetRecordsForDevice(ContendedDevice);
	TestTrue(TEXT("Contended device produced notifications"), ContendedRecords.Num() > 0);
	if (ContendedRecords.Num() > 0)
	{
		TestEqual(TEXT("Last notification names the final owner"), ContendedRecords.Last().NewPlatformUser, ContendedOwner);
	}

	// Flush the game-thread broadcasts the workers deferred, so none fire after the mapper dies.
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
