// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"

#include "Async/Async.h"
#include "Async/Future.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Array.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTLS.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeLock.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS

// Unit coverage for the ordering, thread and payload contracts of the device mapper's three
// mapping-change delegates: OnInputDeviceMappingChangedImmediate (calling thread, under the mapping
// lock), OnInputDeviceConnectionChange and OnInputDevicePairingChange (game thread, after the lock is
// released). Also covers reconnect/remap state transitions and the two concurrency contracts that
// mutate one device from several threads. Each test owns a local mapper; the delegates are static
// and shared, so every assertion filters by this file's device ids.

// Set to 1 to run the tests that pin known mapper bugs. Each asserts the CORRECT behavior and fails
// until its bug is fixed.
#ifndef UE_INPUTDEVICEMAPPER_ENABLE_KNOWN_BUG_TESTS
#define UE_INPUTDEVICEMAPPER_ENABLE_KNOWN_BUG_TESTS 0
#endif

namespace UE::InputDeviceMapperDelegateTest::Private
{
	// Clear of real ids and of every other mapper/registry test file's range.
	constexpr int32 DelegateTestDeviceIdBase = 3000;
	constexpr int32 DelegateTestUserIdBase   = 300;

	constexpr EAutomationTestFlags DelegateTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;
	constexpr EAutomationTestFlags DelegateKnownBugTestFlags = DelegateTestFlags | (UE_INPUTDEVICEMAPPER_ENABLE_KNOWN_BUG_TESTS ? EAutomationTestFlags::None : EAutomationTestFlags::Disabled);

	FInputDeviceId DelegateTestDevice(int32 Offset)
	{
		return FInputDeviceId::CreateFromInternalId(DelegateTestDeviceIdBase + Offset);
	}

	FPlatformUserId DelegateTestUser(int32 Offset)
	{
		return FPlatformUserId::CreateFromInternalId(DelegateTestUserIdBase + Offset);
	}

	/** Runs the game-thread delegate broadcasts that a mapper mutation on another thread deferred. */
	void FlushDelegateTestGameThreadTasks()
	{
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	}

	enum class EMapperDelegateKind : uint8
	{
		Immediate,
		ConnectionChange,
		PairingChange,
	};

	struct FMapperDelegateRecord
	{
		EMapperDelegateKind         Kind            = EMapperDelegateKind::Immediate;
		FInputDeviceId              InputDevice;
		FPlatformUserId             NewPlatformUser;
		FPlatformUserId             OldPlatformUser;
		EInputDeviceConnectionState ConnectionState = EInputDeviceConnectionState::Unknown;
		uint32                      ThreadId        = 0;
	};

	/**
	 * Records the Immediate, ConnectionChange and PairingChange broadcasts in one arrival-ordered list.
	 * ConnectionChange carries no old user, so its OldPlatformUser is NONE; PairingChange carries no
	 * state, so its ConnectionState is Unknown.
	 */
	class FScopedMapperDelegateLog
	{
	public:
		explicit FScopedMapperDelegateLog(IPlatformInputDeviceMapper& InMapper)
			: Mapper(InMapper)
		{
			ImmediateHandle = Mapper.GetOnInputDeviceMappingChangedImmediate().AddLambda(
				[this](FInputDeviceId InputDevice, FPlatformUserId NewPlatformUser, FPlatformUserId OldPlatformUser, EInputDeviceConnectionState ConnectionState)
				{
					AddRecord(EMapperDelegateKind::Immediate, InputDevice, NewPlatformUser, OldPlatformUser, ConnectionState);
				});
			ConnectionHandle = Mapper.GetOnInputDeviceConnectionChange().AddLambda(
				[this](EInputDeviceConnectionState ConnectionState, FPlatformUserId PlatformUser, FInputDeviceId InputDevice)
				{
					AddRecord(EMapperDelegateKind::ConnectionChange, InputDevice, PlatformUser, PLATFORMUSERID_NONE, ConnectionState);
				});
			PairingHandle = Mapper.GetOnInputDevicePairingChange().AddLambda(
				[this](FInputDeviceId InputDevice, FPlatformUserId NewPlatformUser, FPlatformUserId OldPlatformUser)
				{
					AddRecord(EMapperDelegateKind::PairingChange, InputDevice, NewPlatformUser, OldPlatformUser, EInputDeviceConnectionState::Unknown);
				});
		}

		~FScopedMapperDelegateLog()
		{
			// Deliver anything still deferred while subscribed, so nothing fires into a dead log.
			if (IsInGameThread())
			{
				FlushDelegateTestGameThreadTasks();
			}
			Mapper.GetOnInputDeviceMappingChangedImmediate().Remove(ImmediateHandle);
			Mapper.GetOnInputDeviceConnectionChange().Remove(ConnectionHandle);
			Mapper.GetOnInputDevicePairingChange().Remove(PairingHandle);
		}

		TArray<FMapperDelegateRecord> GetRecordsForDevice(FInputDeviceId InputDevice) const
		{
			FScopeLock Lock(&RecordsLock);
			TArray<FMapperDelegateRecord> Result;
			for (const FMapperDelegateRecord& Record : Records)
			{
				if (Record.InputDevice == InputDevice)
				{
					Result.Add(Record);
				}
			}
			return Result;
		}

		int32 CountRecords(FInputDeviceId InputDevice, EMapperDelegateKind Kind) const
		{
			int32 Count = 0;
			for (const FMapperDelegateRecord& Record : GetRecordsForDevice(InputDevice))
			{
				Count += (Record.Kind == Kind) ? 1 : 0;
			}
			return Count;
		}

	private:
		void AddRecord(EMapperDelegateKind Kind, FInputDeviceId InputDevice, FPlatformUserId NewPlatformUser, FPlatformUserId OldPlatformUser, EInputDeviceConnectionState ConnectionState)
		{
			FScopeLock Lock(&RecordsLock);
			Records.Add(FMapperDelegateRecord{ Kind, InputDevice, NewPlatformUser, OldPlatformUser, ConnectionState, FPlatformTLS::GetCurrentThreadId() });
		}

		IPlatformInputDeviceMapper&   Mapper;
		mutable FCriticalSection      RecordsLock;
		TArray<FMapperDelegateRecord> Records;
		FDelegateHandle               ImmediateHandle;
		FDelegateHandle               ConnectionHandle;
		FDelegateHandle               PairingHandle;
	};

	/**
	 * Releases ThreadCount threads together so their work overlaps. The assertions of the tests that
	 * use it hold for every interleaving; the barrier only raises the chance of exposing a race.
	 */
	class FDelegateTestStartBarrier
	{
	public:
		explicit FDelegateTestStartBarrier(int32 InThreadCount)
			: ThreadCount(InThreadCount)
		{
		}

		void ArriveAndWait()
		{
			ArrivedCount.fetch_add(1);
			while (ArrivedCount.load() < ThreadCount)
			{
				FPlatformProcess::Yield();
			}
		}

	private:
		const int32 ThreadCount;
		std::atomic<int32> ArrivedCount{ 0 };
	};

	/** Verifies one record field by field so a mismatch names the field that differs. */
	void TestMapperDelegateRecord(FAutomationTestBase& Test, const TCHAR* What, const FMapperDelegateRecord& Actual, EMapperDelegateKind Kind, FPlatformUserId NewPlatformUser, FPlatformUserId OldPlatformUser, EInputDeviceConnectionState ConnectionState)
	{
		Test.TestTrue(*FString::Printf(TEXT("%s: delegate kind"), What), Actual.Kind == Kind);
		Test.TestEqual(*FString::Printf(TEXT("%s: new user"), What), Actual.NewPlatformUser, NewPlatformUser);
		Test.TestEqual(*FString::Printf(TEXT("%s: old user"), What), Actual.OldPlatformUser, OldPlatformUser);
		Test.TestEqual(*FString::Printf(TEXT("%s: connection state"), What), Actual.ConnectionState, ConnectionState);
	}
}

using namespace UE::InputDeviceMapperDelegateTest::Private;

// On the game thread a map fires Immediate and then ConnectionChange, both before the call returns.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperDelegateMapOrderTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Delegates.GameThreadMapOrder",
	DelegateTestFlags)

bool FInputDeviceMapperDelegateMapOrderTest::RunTest(const FString& /*Parameters*/)
{
	if (!TestTrue(TEXT("Test runs on the game thread"), IsInGameThread()))
	{
		return false;
	}

	FGenericPlatformInputDeviceMapper Mapper(true, false);
	FScopedMapperDelegateLog Log(Mapper);

	Mapper.Internal_MapInputDeviceToUser(DelegateTestDevice(1), DelegateTestUser(1), EInputDeviceConnectionState::Connected);

	const TArray<FMapperDelegateRecord> Records = Log.GetRecordsForDevice(DelegateTestDevice(1));
	if (TestEqual(TEXT("Immediate and ConnectionChange both fired synchronously"), Records.Num(), 2))
	{
		TestMapperDelegateRecord(*this, TEXT("First record"), Records[0], EMapperDelegateKind::Immediate, DelegateTestUser(1), PLATFORMUSERID_NONE, EInputDeviceConnectionState::Connected);
		TestMapperDelegateRecord(*this, TEXT("Second record"), Records[1], EMapperDelegateKind::ConnectionChange, DelegateTestUser(1), PLATFORMUSERID_NONE, EInputDeviceConnectionState::Connected);
		TestEqual(TEXT("ConnectionChange fired on the calling (game) thread"), Records[1].ThreadId, FPlatformTLS::GetCurrentThreadId());
	}
	return true;
}

// On the game thread a pairing change fires Immediate and then PairingChange, and no ConnectionChange.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperDelegatePairingOrderTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Delegates.GameThreadPairingChangeOrder",
	DelegateTestFlags)

bool FInputDeviceMapperDelegatePairingOrderTest::RunTest(const FString& /*Parameters*/)
{
	if (!TestTrue(TEXT("Test runs on the game thread"), IsInGameThread()))
	{
		return false;
	}

	FGenericPlatformInputDeviceMapper Mapper(true, false);
	Mapper.Internal_MapInputDeviceToUser(DelegateTestDevice(2), DelegateTestUser(1), EInputDeviceConnectionState::Connected);

	FScopedMapperDelegateLog Log(Mapper);
	Mapper.Internal_ChangeInputDeviceUserMapping(DelegateTestDevice(2), DelegateTestUser(2), DelegateTestUser(1));

	const TArray<FMapperDelegateRecord> Records = Log.GetRecordsForDevice(DelegateTestDevice(2));
	if (TestEqual(TEXT("Immediate and PairingChange both fired synchronously, and nothing else"), Records.Num(), 2))
	{
		TestMapperDelegateRecord(*this, TEXT("First record"), Records[0], EMapperDelegateKind::Immediate, DelegateTestUser(2), DelegateTestUser(1), EInputDeviceConnectionState::Connected);
		TestMapperDelegateRecord(*this, TEXT("Second record"), Records[1], EMapperDelegateKind::PairingChange, DelegateTestUser(2), DelegateTestUser(1), EInputDeviceConnectionState::Unknown);
	}
	return true;
}

// Mutations on a worker fire Immediate on the worker at once, and defer ConnectionChange and
// PairingChange to the game thread, where they arrive in mutation order.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperDelegateWorkerDeferredTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Delegates.WorkerMutationsDeferredToGameThread",
	DelegateTestFlags)

bool FInputDeviceMapperDelegateWorkerDeferredTest::RunTest(const FString& /*Parameters*/)
{
	if (!TestTrue(TEXT("Test runs on the game thread"), IsInGameThread()))
	{
		return false;
	}

	FGenericPlatformInputDeviceMapper Mapper(true, false);
	FScopedMapperDelegateLog Log(Mapper);
	const FInputDeviceId Device = DelegateTestDevice(3);

	uint32 WorkerThreadId = 0;
	Async(EAsyncExecution::Thread, [&Mapper, &WorkerThreadId, Device]()
	{
		WorkerThreadId = FPlatformTLS::GetCurrentThreadId();
		Mapper.Internal_MapInputDeviceToUser(Device, DelegateTestUser(1), EInputDeviceConnectionState::Connected);
		Mapper.Internal_ChangeInputDeviceUserMapping(Device, DelegateTestUser(2), DelegateTestUser(1));
		Mapper.Internal_SetInputDeviceConnectionState(Device, EInputDeviceConnectionState::Disconnected);
	}).Wait();

	TArray<FMapperDelegateRecord> Records = Log.GetRecordsForDevice(Device);
	if (TestEqual(TEXT("Before the game thread runs, only the three Immediate records exist"), Records.Num(), 3))
	{
		TestMapperDelegateRecord(*this, TEXT("Immediate for the map"), Records[0], EMapperDelegateKind::Immediate, DelegateTestUser(1), PLATFORMUSERID_NONE, EInputDeviceConnectionState::Connected);
		TestMapperDelegateRecord(*this, TEXT("Immediate for the pairing change"), Records[1], EMapperDelegateKind::Immediate, DelegateTestUser(2), DelegateTestUser(1), EInputDeviceConnectionState::Connected);
		TestMapperDelegateRecord(*this, TEXT("Immediate for the disconnect"), Records[2], EMapperDelegateKind::Immediate, DelegateTestUser(2), DelegateTestUser(2), EInputDeviceConnectionState::Disconnected);
		for (const FMapperDelegateRecord& Record : Records)
		{
			TestEqual(TEXT("Immediate fired on the worker thread"), Record.ThreadId, WorkerThreadId);
		}
	}

	FlushDelegateTestGameThreadTasks();

	Records = Log.GetRecordsForDevice(Device);
	if (TestEqual(TEXT("The three deferred records arrived on the game thread"), Records.Num(), 6))
	{
		TestMapperDelegateRecord(*this, TEXT("Deferred map"), Records[3], EMapperDelegateKind::ConnectionChange, DelegateTestUser(1), PLATFORMUSERID_NONE, EInputDeviceConnectionState::Connected);
		TestMapperDelegateRecord(*this, TEXT("Deferred pairing change"), Records[4], EMapperDelegateKind::PairingChange, DelegateTestUser(2), DelegateTestUser(1), EInputDeviceConnectionState::Unknown);
		TestMapperDelegateRecord(*this, TEXT("Deferred disconnect"), Records[5], EMapperDelegateKind::ConnectionChange, DelegateTestUser(2), PLATFORMUSERID_NONE, EInputDeviceConnectionState::Disconnected);
		for (int32 Index = 3; Index < Records.Num(); ++Index)
		{
			TestEqual(TEXT("Deferred record fired on the game thread"), Records[Index].ThreadId, FPlatformTLS::GetCurrentThreadId());
		}
	}
	return true;
}

// KNOWN BUG: a pairing change whose OldUserId does not match the current owner leaves the table
// untouched and fires no Immediate record, yet returns true and still broadcasts
// OnInputDevicePairingChange, so game-thread listeners move a device that never moved.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperDelegateStalePairingTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.KnownBug.StalePairingChangeDoesNotBroadcast",
	DelegateKnownBugTestFlags)

bool FInputDeviceMapperDelegateStalePairingTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	Mapper.Internal_MapInputDeviceToUser(DelegateTestDevice(4), DelegateTestUser(1), EInputDeviceConnectionState::Connected);

	FScopedMapperDelegateLog Log(Mapper);
	const bool bChanged = Mapper.Internal_ChangeInputDeviceUserMapping(DelegateTestDevice(4), DelegateTestUser(3), DelegateTestUser(2));
	FlushDelegateTestGameThreadTasks();

	TestEqual(TEXT("Owner is unchanged"), Mapper.GetUserForInputDevice(DelegateTestDevice(4)), DelegateTestUser(1));
	TestFalse(TEXT("A pairing change that changed nothing reports failure"), bChanged);
	TestEqual(TEXT("No PairingChange broadcast for a pairing change that changed nothing"), Log.CountRecords(DelegateTestDevice(4), EMapperDelegateKind::PairingChange), 0);
	return true;
}

// An identical re-map is suppressed on the Immediate delegate but still broadcasts ConnectionChange,
// so game-thread listeners see a duplicate "connected" that Immediate mirrors do not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperDelegateRedundantMapTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Delegates.RedundantMapStillFiresConnectionChange",
	DelegateTestFlags)

bool FInputDeviceMapperDelegateRedundantMapTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	FScopedMapperDelegateLog Log(Mapper);

	Mapper.Internal_MapInputDeviceToUser(DelegateTestDevice(5), DelegateTestUser(1), EInputDeviceConnectionState::Connected);
	Mapper.Internal_MapInputDeviceToUser(DelegateTestDevice(5), DelegateTestUser(1), EInputDeviceConnectionState::Connected);
	FlushDelegateTestGameThreadTasks();

	TestEqual(TEXT("Immediate fired once"), Log.CountRecords(DelegateTestDevice(5), EMapperDelegateKind::Immediate), 1);
	TestEqual(TEXT("ConnectionChange fired for both maps"), Log.CountRecords(DelegateTestDevice(5), EMapperDelegateKind::ConnectionChange), 2);
	return true;
}

// Every listener reads the already-committed mapping: Immediate under the (recursive) mapping lock on
// the same thread, the game-thread delegates after the lock is released. A PairingChange listener can
// therefore re-enter the mapper and change the mapping again without deadlocking.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperDelegateCommittedStateTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Delegates.ListenersObserveCommittedState",
	DelegateTestFlags)

bool FInputDeviceMapperDelegateCommittedStateTest::RunTest(const FString& /*Parameters*/)
{
	if (!TestTrue(TEXT("Test runs on the game thread"), IsInGameThread()))
	{
		return false;
	}

	FGenericPlatformInputDeviceMapper Mapper(true, false);
	const FInputDeviceId Device = DelegateTestDevice(6);

	TArray<FPlatformUserId> ImmediateObservedOwners;
	TArray<FPlatformUserId> ConnectionObservedOwners;
	TArray<FPlatformUserId> PairingObservedOwners;
	bool bReentered = false;

	const FDelegateHandle ImmediateHandle = Mapper.GetOnInputDeviceMappingChangedImmediate().AddLambda(
		[&Mapper, &ImmediateObservedOwners, Device](FInputDeviceId InputDevice, FPlatformUserId, FPlatformUserId, EInputDeviceConnectionState)
		{
			if (InputDevice == Device)
			{
				ImmediateObservedOwners.Add(Mapper.GetUserForInputDevice(InputDevice));
			}
		});
	const FDelegateHandle ConnectionHandle = Mapper.GetOnInputDeviceConnectionChange().AddLambda(
		[&Mapper, &ConnectionObservedOwners, Device](EInputDeviceConnectionState, FPlatformUserId, FInputDeviceId InputDevice)
		{
			if (InputDevice == Device)
			{
				ConnectionObservedOwners.Add(Mapper.GetUserForInputDevice(InputDevice));
			}
		});
	const FDelegateHandle PairingHandle = Mapper.GetOnInputDevicePairingChange().AddLambda(
		[&Mapper, &PairingObservedOwners, &bReentered, Device](FInputDeviceId InputDevice, FPlatformUserId, FPlatformUserId)
		{
			if (InputDevice == Device)
			{
				PairingObservedOwners.Add(Mapper.GetUserForInputDevice(InputDevice));
				if (!bReentered)
				{
					bReentered = true;
					Mapper.Internal_ChangeInputDeviceUserMapping(InputDevice, DelegateTestUser(3), DelegateTestUser(2));
				}
			}
		});

	Mapper.Internal_MapInputDeviceToUser(Device, DelegateTestUser(1), EInputDeviceConnectionState::Connected);
	Mapper.Internal_ChangeInputDeviceUserMapping(Device, DelegateTestUser(2), DelegateTestUser(1));

	Mapper.GetOnInputDeviceMappingChangedImmediate().Remove(ImmediateHandle);
	Mapper.GetOnInputDeviceConnectionChange().Remove(ConnectionHandle);
	Mapper.GetOnInputDevicePairingChange().Remove(PairingHandle);

	const TArray<FPlatformUserId> ExpectedImmediateOwners = { DelegateTestUser(1), DelegateTestUser(2), DelegateTestUser(3) };
	const TArray<FPlatformUserId> ExpectedConnectionOwners = { DelegateTestUser(1) };
	const TArray<FPlatformUserId> ExpectedPairingOwners = { DelegateTestUser(2), DelegateTestUser(3) };
	TestTrue(TEXT("Immediate listeners read the owner the change committed"), ImmediateObservedOwners == ExpectedImmediateOwners);
	TestTrue(TEXT("ConnectionChange listeners read the owner the map committed"), ConnectionObservedOwners == ExpectedConnectionOwners);
	TestTrue(TEXT("PairingChange listeners read the committed owner, including during re-entry"), PairingObservedOwners == ExpectedPairingOwners);
	TestEqual(TEXT("The re-entrant change from the listener took effect"), Mapper.GetUserForInputDevice(Device), DelegateTestUser(3));
	return true;
}

// A connection-state change reports the unchanged owner as both old and new user; on a never-mapped
// device both are the generic mapper's unpaired user (NONE).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperDelegateStatePayloadTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Delegates.ConnectionStateImmediatePayload",
	DelegateTestFlags)

bool FInputDeviceMapperDelegateStatePayloadTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	Mapper.Internal_MapInputDeviceToUser(DelegateTestDevice(7), DelegateTestUser(7), EInputDeviceConnectionState::Connected);

	FScopedMapperDelegateLog Log(Mapper);
	Mapper.Internal_SetInputDeviceConnectionState(DelegateTestDevice(7), EInputDeviceConnectionState::Disconnected);
	Mapper.Internal_SetInputDeviceConnectionState(DelegateTestDevice(8), EInputDeviceConnectionState::Connected);

	const TArray<FMapperDelegateRecord> MappedRecords = Log.GetRecordsForDevice(DelegateTestDevice(7));
	if (TestTrue(TEXT("Mapped device produced records"), MappedRecords.Num() > 0))
	{
		TestMapperDelegateRecord(*this, TEXT("Mapped device"), MappedRecords[0], EMapperDelegateKind::Immediate, DelegateTestUser(7), DelegateTestUser(7), EInputDeviceConnectionState::Disconnected);
	}

	const TArray<FMapperDelegateRecord> UnmappedRecords = Log.GetRecordsForDevice(DelegateTestDevice(8));
	if (TestTrue(TEXT("Unmapped device produced records"), UnmappedRecords.Num() > 0))
	{
		TestMapperDelegateRecord(*this, TEXT("Unmapped device"), UnmappedRecords[0], EMapperDelegateKind::Immediate, Mapper.GetUserForUnpairedInputDevices(), PLATFORMUSERID_NONE, EInputDeviceConnectionState::Connected);
	}
	return true;
}

// Disconnect then reconnect keeps the device's id and owner, and each transition notifies both the
// Immediate and the ConnectionChange listeners once.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperDelegateReconnectTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Connection.DisconnectReconnectKeepsOwner",
	DelegateTestFlags)

bool FInputDeviceMapperDelegateReconnectTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	const FInputDeviceId Device = DelegateTestDevice(9);
	Mapper.Internal_MapInputDeviceToUser(Device, DelegateTestUser(9), EInputDeviceConnectionState::Connected);

	FScopedMapperDelegateLog Log(Mapper);
	TestTrue(TEXT("Disconnect succeeds"), Mapper.Internal_SetInputDeviceConnectionState(Device, EInputDeviceConnectionState::Disconnected));
	TestTrue(TEXT("Reconnect succeeds"), Mapper.Internal_SetInputDeviceConnectionState(Device, EInputDeviceConnectionState::Connected));
	FlushDelegateTestGameThreadTasks();

	TestEqual(TEXT("Owner survives the reconnect"), Mapper.GetUserForInputDevice(Device), DelegateTestUser(9));
	TestEqual(TEXT("State reads Connected"), Mapper.GetInputDeviceConnectionState(Device), EInputDeviceConnectionState::Connected);
	TestEqual(TEXT("Two Immediate records"), Log.CountRecords(Device, EMapperDelegateKind::Immediate), 2);
	TestEqual(TEXT("Two ConnectionChange records"), Log.CountRecords(Device, EMapperDelegateKind::ConnectionChange), 2);

	const TArray<FMapperDelegateRecord> Records = Log.GetRecordsForDevice(Device);
	if (Records.Num() == 4)
	{
		TestEqual(TEXT("Last ConnectionChange carries Connected"), Records.Last().ConnectionState, EInputDeviceConnectionState::Connected);
		TestEqual(TEXT("Last ConnectionChange carries the owner"), Records.Last().NewPlatformUser, DelegateTestUser(9));
	}
	return true;
}

// A disconnected device can change owner; it stays disconnected, and a later reconnect reports the
// new owner.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperDelegateRemapDisconnectedTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Connection.RemapWhileDisconnected",
	DelegateTestFlags)

bool FInputDeviceMapperDelegateRemapDisconnectedTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	const FInputDeviceId Device = DelegateTestDevice(10);
	Mapper.Internal_MapInputDeviceToUser(Device, DelegateTestUser(1), EInputDeviceConnectionState::Disconnected);

	FScopedMapperDelegateLog Log(Mapper);
	TestTrue(TEXT("Remapping a disconnected device succeeds"), Mapper.Internal_ChangeInputDeviceUserMapping(Device, DelegateTestUser(2), DelegateTestUser(1)));
	TestEqual(TEXT("Owner moved"), Mapper.GetUserForInputDevice(Device), DelegateTestUser(2));
	TestEqual(TEXT("State is still Disconnected"), Mapper.GetInputDeviceConnectionState(Device), EInputDeviceConnectionState::Disconnected);

	TArray<FMapperDelegateRecord> Records = Log.GetRecordsForDevice(Device);
	if (TestTrue(TEXT("The remap produced records"), Records.Num() > 0))
	{
		TestMapperDelegateRecord(*this, TEXT("Remap"), Records[0], EMapperDelegateKind::Immediate, DelegateTestUser(2), DelegateTestUser(1), EInputDeviceConnectionState::Disconnected);
	}

	Mapper.Internal_SetInputDeviceConnectionState(Device, EInputDeviceConnectionState::Connected);
	FlushDelegateTestGameThreadTasks();

	Records = Log.GetRecordsForDevice(Device);
	TestEqual(TEXT("Reconnect resolves to the new owner"), Records.Last().NewPlatformUser, DelegateTestUser(2));
	TestTrue(TEXT("Reconnect notified ConnectionChange"), Records.Last().Kind == EMapperDelegateKind::ConnectionChange);
	return true;
}

// Setting Unknown on a never-mapped device is a no-op: Unknown is what an unmapped device already reads as.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperDelegateUnknownStateTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Connection.UnknownStateOnUnmappedDeviceIsNoOp",
	DelegateTestFlags)

bool FInputDeviceMapperDelegateUnknownStateTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	FScopedMapperDelegateLog Log(Mapper);

	TArray<FInputDeviceId> DevicesBefore;
	Mapper.GetAllInputDevices(DevicesBefore);

	TestFalse(TEXT("Setting Unknown on an unmapped device reports no change"), Mapper.Internal_SetInputDeviceConnectionState(DelegateTestDevice(11), EInputDeviceConnectionState::Unknown));
	FlushDelegateTestGameThreadTasks();

	TArray<FInputDeviceId> DevicesAfter;
	Mapper.GetAllInputDevices(DevicesAfter);
	TestEqual(TEXT("No table entry was created"), DevicesAfter.Num(), DevicesBefore.Num());
	TestEqual(TEXT("No delegate fired"), Log.GetRecordsForDevice(DelegateTestDevice(11)).Num(), 0);
	return true;
}

// KNOWN BUG: a first-time map to (NONE, Invalid) - including Internal_SetInputDeviceConnectionState
// with Invalid on a never-mapped device - creates a table entry but fires no Immediate record,
// because the change test compares against the default entry {NONE, Invalid}. Immediate mirrors miss
// the entry while ConnectionChange listeners still hear about it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperDelegateInvalidFirstMapTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.KnownBug.FirstMapToInvalidStateNotifiesImmediate",
	DelegateKnownBugTestFlags)

bool FInputDeviceMapperDelegateInvalidFirstMapTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	FScopedMapperDelegateLog Log(Mapper);

	Mapper.Internal_SetInputDeviceConnectionState(DelegateTestDevice(12), EInputDeviceConnectionState::Invalid);
	Mapper.Internal_MapInputDeviceToUser(DelegateTestDevice(13), PLATFORMUSERID_NONE, EInputDeviceConnectionState::Invalid);

	TestEqual(TEXT("Creating an entry through a state change notifies Immediate listeners"), Log.CountRecords(DelegateTestDevice(12), EMapperDelegateKind::Immediate), 1);
	TestEqual(TEXT("Creating an entry through a map notifies Immediate listeners"), Log.CountRecords(DelegateTestDevice(13), EMapperDelegateKind::Immediate), 1);
	return true;
}

// Internal_SetInputDeviceConnectionState reads the owner and writes it back under one hold of the
// mapping lock, so a concurrent pairing change is never overwritten with the stale owner. If it were,
// a later pairing change would carry a wrong OldUserId and be skipped, and the Immediate count and
// final owner below would come out wrong.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperDelegateStateVsPairingRaceTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Concurrency.ConnectionStateDoesNotRevertPairingChange",
	DelegateTestFlags)

bool FInputDeviceMapperDelegateStateVsPairingRaceTest::RunTest(const FString& /*Parameters*/)
{
	// Odd so the pairing ping-pong ends on UserB; even so the state toggles end on Connected.
	constexpr int32 PairingChangeCount = 501;
	constexpr int32 StateToggleCount = 500;

	FGenericPlatformInputDeviceMapper Mapper(true, false);
	const FInputDeviceId Device = DelegateTestDevice(14);
	const FPlatformUserId UserA = DelegateTestUser(1);
	const FPlatformUserId UserB = DelegateTestUser(2);
	Mapper.Internal_MapInputDeviceToUser(Device, UserA, EInputDeviceConnectionState::Connected);

	FScopedMapperDelegateLog Log(Mapper);
	FDelegateTestStartBarrier StartBarrier(2);

	TFuture<void> StateWorker = Async(EAsyncExecution::Thread, [&Mapper, &StartBarrier, Device]()
	{
		StartBarrier.ArriveAndWait();
		for (int32 Toggle = 0; Toggle < StateToggleCount; ++Toggle)
		{
			Mapper.Internal_SetInputDeviceConnectionState(Device, (Toggle % 2 == 0) ? EInputDeviceConnectionState::Disconnected : EInputDeviceConnectionState::Connected);
		}
	});
	TFuture<void> PairingWorker = Async(EAsyncExecution::Thread, [&Mapper, &StartBarrier, Device, UserA, UserB]()
	{
		StartBarrier.ArriveAndWait();
		for (int32 Change = 0; Change < PairingChangeCount; ++Change)
		{
			const bool bAToB = (Change % 2 == 0);
			Mapper.Internal_ChangeInputDeviceUserMapping(Device, bAToB ? UserB : UserA, bAToB ? UserA : UserB);
		}
	});
	StateWorker.Wait();
	PairingWorker.Wait();
	FlushDelegateTestGameThreadTasks();

	TestEqual(TEXT("Final owner is the last pairing change's target"), Mapper.GetUserForInputDevice(Device), UserB);
	TestEqual(TEXT("Final state is the last state toggle"), Mapper.GetInputDeviceConnectionState(Device), EInputDeviceConnectionState::Connected);

	int32 OwnerChangeCount = 0;
	FPlatformUserId LastImmediateOwner = PLATFORMUSERID_NONE;
	for (const FMapperDelegateRecord& Record : Log.GetRecordsForDevice(Device))
	{
		if (Record.Kind == EMapperDelegateKind::Immediate)
		{
			OwnerChangeCount += (Record.NewPlatformUser != Record.OldPlatformUser) ? 1 : 0;
			LastImmediateOwner = Record.NewPlatformUser;
		}
	}
	TestEqual(TEXT("Every pairing change applied (none saw a reverted owner)"), OwnerChangeCount, PairingChangeCount);
	TestEqual(TEXT("Last Immediate record names the final owner"), LastImmediateOwner, UserB);
	return true;
}

// Several threads race to move one device away from the same owner. Exactly one change applies, and
// the Immediate record and the table agree on the winner.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperDelegateRacingPairingTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Concurrency.RacingPairingChangesHaveOneWinner",
	DelegateTestFlags)

bool FInputDeviceMapperDelegateRacingPairingTest::RunTest(const FString& /*Parameters*/)
{
	constexpr int32 ThreadCount = 4;

	FGenericPlatformInputDeviceMapper Mapper(true, false);
	const FInputDeviceId Device = DelegateTestDevice(15);
	const FPlatformUserId StartOwner = DelegateTestUser(0);
	Mapper.Internal_MapInputDeviceToUser(Device, StartOwner, EInputDeviceConnectionState::Connected);

	FScopedMapperDelegateLog Log(Mapper);
	FDelegateTestStartBarrier StartBarrier(ThreadCount);

	TArray<TFuture<void>> Workers;
	for (int32 ThreadIndex = 0; ThreadIndex < ThreadCount; ++ThreadIndex)
	{
		const FPlatformUserId TargetOwner = DelegateTestUser(1 + ThreadIndex);
		Workers.Add(Async(EAsyncExecution::Thread, [&Mapper, &StartBarrier, Device, StartOwner, TargetOwner]()
		{
			StartBarrier.ArriveAndWait();
			Mapper.Internal_ChangeInputDeviceUserMapping(Device, TargetOwner, StartOwner);
		}));
	}
	for (TFuture<void>& Worker : Workers)
	{
		Worker.Wait();
	}
	FlushDelegateTestGameThreadTasks();

	TArray<FMapperDelegateRecord> ImmediateRecords;
	for (const FMapperDelegateRecord& Record : Log.GetRecordsForDevice(Device))
	{
		if (Record.Kind == EMapperDelegateKind::Immediate)
		{
			ImmediateRecords.Add(Record);
		}
	}

	if (TestEqual(TEXT("Exactly one racing change applied"), ImmediateRecords.Num(), 1))
	{
		TestEqual(TEXT("The winner moved the device from the start owner"), ImmediateRecords[0].OldPlatformUser, StartOwner);
		TestEqual(TEXT("The table holds the winner's target"), Mapper.GetUserForInputDevice(Device), ImmediateRecords[0].NewPlatformUser);
	}
	return true;
}

#undef UE_INPUTDEVICEMAPPER_ENABLE_KNOWN_BUG_TESTS

#endif // WITH_DEV_AUTOMATION_TESTS
