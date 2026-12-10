// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"

#include "Async/Async.h"
#include "Async/Future.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "GenericPlatform/InputDeviceMappingPolicy.h"
#include "HAL/PlatformProcess.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeLock.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS

// Unit coverage for FGenericPlatformInputDeviceMapper's id allocation, query semantics, unpaired-user
// handling, logout unpairing, the legacy ControllerId remap and the newly-connected-device policy.
// Every test owns a local mapper (or FAllocationTestMapper) instance, so mapping state never touches
// the process-wide platform mapper. The mapping-change delegates are static and shared, so any id
// that reaches a mutator is drawn from this file's range.

// Set to 1 to run the tests that pin known mapper bugs. Each asserts the CORRECT behavior and fails
// until its bug is fixed.
#ifndef UE_INPUTDEVICEMAPPER_ENABLE_KNOWN_BUG_TESTS
#define UE_INPUTDEVICEMAPPER_ENABLE_KNOWN_BUG_TESTS 0
#endif

namespace UE::InputDeviceMapperAllocationTest::Private
{
	// Clear of real ids and of every other mapper/registry test file's range.
	constexpr int32 AllocationTestDeviceIdBase = 2000;
	constexpr int32 AllocationTestUserIdBase   = 200;

	constexpr EAutomationTestFlags AllocationTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;
	constexpr EAutomationTestFlags AllocationKnownBugTestFlags = AllocationTestFlags | (UE_INPUTDEVICEMAPPER_ENABLE_KNOWN_BUG_TESTS ? EAutomationTestFlags::None : EAutomationTestFlags::Disabled);

	FInputDeviceId AllocationTestDevice(int32 Offset)
	{
		return FInputDeviceId::CreateFromInternalId(AllocationTestDeviceIdBase + Offset);
	}

	FPlatformUserId AllocationTestUser(int32 Offset)
	{
		return FPlatformUserId::CreateFromInternalId(AllocationTestUserIdBase + Offset);
	}

	/**
	 * Generic mapper with the platform customization points a real platform overrides (unpaired user,
	 * unique-user-per-device, max user count, unpair-on-logout) made settable, plus read access to the
	 * protected allocation state.
	 */
	class FAllocationTestMapper final : public FGenericPlatformInputDeviceMapper
	{
	public:
		FAllocationTestMapper()
			: FGenericPlatformInputDeviceMapper(/*bUsingControllerIdAsUserId*/ true, /*bShouldBroadcastLegacyDelegates*/ false)
		{
		}

		virtual FPlatformUserId GetUserForUnpairedInputDevices() const override
		{
			return UnpairedUser;
		}

		virtual int32 GetMaxPlatformUserCount() const override
		{
			return MaxUserCount;
		}

		void SetUnpairedUser(FPlatformUserId InUnpairedUser)
		{
			UnpairedUser = InUnpairedUser;
		}

		void SetMaxUserCount(int32 InMaxUserCount)
		{
			MaxUserCount = InMaxUserCount;
		}

		void SetCreateUniqueUserForEachDevice(bool bInCreateUniqueUser)
		{
			bHasCreateUniqueUserOverride = true;
			bCreateUniqueUser = bInCreateUniqueUser;
		}

		void SetUnpairInputDevicesWhenLoggingOut(bool bInUnpair)
		{
			bUnpairInputDevicesWhenLoggingOut = bInUnpair;
		}

		/** Calls the login handler directly: broadcasting FCoreDelegates::OnUserLoginChangedEvent would also reach every other live mapper. */
		void SimulateLoginChange(bool bLoggedIn, int32 UserIndex)
		{
			OnUserLoginChangedEvent(bLoggedIn, UserIndex, UserIndex);
		}

		int32 GetAllocatedUserCount() const
		{
			FScopeLock Lock(&DeviceMappingLock);
			return AllocatedPlatformUserIds.Num();
		}

	protected:
		virtual bool ShouldCreateUniqueUserForEachDevice() const override
		{
			return bHasCreateUniqueUserOverride ? bCreateUniqueUser : FGenericPlatformInputDeviceMapper::ShouldCreateUniqueUserForEachDevice();
		}

	private:
		FPlatformUserId UnpairedUser = PLATFORMUSERID_NONE;
		int32 MaxUserCount = 1000;
		bool bHasCreateUniqueUserOverride = false;
		bool bCreateUniqueUser = false;
	};

	/**
	 * Releases ThreadCount threads together so their work overlaps. Correctness never depends on
	 * the overlap, only the chance of exposing a race does.
	 */
	class FAllocationTestStartBarrier
	{
	public:
		explicit FAllocationTestStartBarrier(int32 InThreadCount)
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
}

using namespace UE::InputDeviceMapperAllocationTest::Private;

// A fresh mapper owns exactly the default device on the primary user, which is what Slate relies on
// for a keyboard/mouse user before any platform device connects.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocConstructionDefaultsTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Construction.DefaultDeviceMappedToPrimary",
	AllocationTestFlags)

bool FInputDeviceMapperAllocConstructionDefaultsTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	const FInputDeviceId DefaultDevice = Mapper.GetDefaultInputDevice();
	const FPlatformUserId PrimaryUser = Mapper.GetPrimaryPlatformUser();

	TestEqual(TEXT("Primary platform user is internal id 0"), PrimaryUser.GetInternalId(), 0);
	TestEqual(TEXT("Default input device is internal id 0"), DefaultDevice.GetId(), 0);
	TestEqual(TEXT("Default device is owned by the primary user"), Mapper.GetUserForInputDevice(DefaultDevice), PrimaryUser);
	TestEqual(TEXT("Default device is Connected"), Mapper.GetInputDeviceConnectionState(DefaultDevice), EInputDeviceConnectionState::Connected);
	TestEqual(TEXT("Default device is the primary user's primary device"), Mapper.GetPrimaryInputDeviceForUser(PrimaryUser), DefaultDevice);

	TArray<FInputDeviceId> AllDevices;
	TestEqual(TEXT("Only the default device is mapped"), Mapper.GetAllInputDevices(AllDevices), 1);

	TArray<FPlatformUserId> ActiveUsers;
	TestEqual(TEXT("Only the primary user is active"), Mapper.GetAllActiveUsers(ActiveUsers), 1);
	TestTrue(TEXT("The active user is the primary user"), ActiveUsers.Contains(PrimaryUser));

	TestEqual(TEXT("No allocated user is without a device"), Mapper.GetFirstPlatformUserWithNoInputDevice(), PLATFORMUSERID_NONE);
	return true;
}

// The test isolation strategy of this suite: two mapper instances never share mapping state.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocInstancesIndependentTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Construction.InstancesAreIndependent",
	AllocationTestFlags)

bool FInputDeviceMapperAllocInstancesIndependentTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper MapperA(true, false);
	FGenericPlatformInputDeviceMapper MapperB(true, false);

	MapperA.Internal_MapInputDeviceToUser(AllocationTestDevice(0), AllocationTestUser(0), EInputDeviceConnectionState::Connected);

	TestEqual(TEXT("Mapper A sees its own mapping"), MapperA.GetUserForInputDevice(AllocationTestDevice(0)), AllocationTestUser(0));
	TestEqual(TEXT("Mapper B does not see mapper A's mapping"), MapperB.GetUserForInputDevice(AllocationTestDevice(0)), PLATFORMUSERID_NONE);
	TestEqual(TEXT("Mapper B reads the device as Unknown"), MapperB.GetInputDeviceConnectionState(AllocationTestDevice(0)), EInputDeviceConnectionState::Unknown);
	return true;
}

// Allocated device ids are consecutive, start past the highest explicitly mapped id (so a
// platform-chosen id and an allocated id can never collide), and are not mapped by allocation.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocDeviceIdsTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Allocation.DeviceIdsSkipPastExplicitMap",
	AllocationTestFlags)

bool FInputDeviceMapperAllocDeviceIdsTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(0), AllocationTestUser(0), EInputDeviceConnectionState::Connected);

	const FInputDeviceId FirstAllocated = Mapper.AllocateNewInputDeviceId();
	const FInputDeviceId SecondAllocated = Mapper.AllocateNewInputDeviceId();

	TestEqual(TEXT("First allocated id follows the highest mapped id"), FirstAllocated, AllocationTestDevice(1));
	TestEqual(TEXT("Second allocated id follows the first"), SecondAllocated, AllocationTestDevice(2));
	TestEqual(TEXT("Allocation does not map the device"), Mapper.GetInputDeviceConnectionState(FirstAllocated), EInputDeviceConnectionState::Unknown);
	TestEqual(TEXT("Allocated device has no owner"), Mapper.GetUserForInputDevice(FirstAllocated), PLATFORMUSERID_NONE);
	return true;
}

// Allocated user ids start past the highest explicitly mapped user and are tracked as allocated.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocUserIdsTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Allocation.UserIdsSkipPastExplicitMap",
	AllocationTestFlags)

bool FInputDeviceMapperAllocUserIdsTest::RunTest(const FString& /*Parameters*/)
{
	FAllocationTestMapper Mapper;
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(0), AllocationTestUser(0), EInputDeviceConnectionState::Connected);
	const int32 AllocatedCountBefore = Mapper.GetAllocatedUserCount();

	const FPlatformUserId FirstAllocated = Mapper.AllocateNewUserId();
	const FPlatformUserId SecondAllocated = Mapper.AllocateNewUserId();

	TestEqual(TEXT("First allocated user follows the highest mapped user"), FirstAllocated, AllocationTestUser(1));
	TestEqual(TEXT("Second allocated user follows the first"), SecondAllocated, AllocationTestUser(2));
	TestEqual(TEXT("Both users are tracked as allocated"), Mapper.GetAllocatedUserCount(), AllocatedCountBefore + 2);
	return true;
}

// KNOWN BUG: Internal_ChangeInputDeviceUserMapping does not advance LastPlatformUserId the way
// Internal_MapInputDeviceToUser does, so AllocateNewUserId can return a user that already owns a device.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocUserIdAfterPairingChangeTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.KnownBug.AllocatedUserSkipsPastPairingChangeTarget",
	AllocationKnownBugTestFlags)

bool FInputDeviceMapperAllocUserIdAfterPairingChangeTest::RunTest(const FString& /*Parameters*/)
{
	FAllocationTestMapper Mapper;
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(0), AllocationTestUser(0), EInputDeviceConnectionState::Connected);
	Mapper.Internal_ChangeInputDeviceUserMapping(AllocationTestDevice(0), AllocationTestUser(1), AllocationTestUser(0));

	const FPlatformUserId Allocated = Mapper.AllocateNewUserId();
	TestNotEqual(TEXT("Allocated user is not the pairing-change target"), Allocated, AllocationTestUser(1));

	TArray<FInputDeviceId> AllocatedUserDevices;
	TestEqual(TEXT("A newly allocated user owns no devices"), Mapper.GetAllInputDevicesForUser(Allocated, AllocatedUserDevices), 0);
	return true;
}

// AllocateNewUserId is safe to call from several threads: every caller gets a distinct id and the
// ids form one contiguous run.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocConcurrentUsersTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Allocation.ConcurrentUserAllocationIsUnique",
	AllocationTestFlags)

bool FInputDeviceMapperAllocConcurrentUsersTest::RunTest(const FString& /*Parameters*/)
{
	constexpr int32 ThreadCount = 4;
	constexpr int32 AllocationsPerThread = 16;

	FAllocationTestMapper Mapper;
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(0), AllocationTestUser(0), EInputDeviceConnectionState::Connected);

	FAllocationTestStartBarrier StartBarrier(ThreadCount);
	TArray<TArray<FPlatformUserId>> PerThreadUsers;
	PerThreadUsers.SetNum(ThreadCount);

	TArray<TFuture<void>> Workers;
	for (int32 ThreadIndex = 0; ThreadIndex < ThreadCount; ++ThreadIndex)
	{
		TArray<FPlatformUserId>& ThreadUsers = PerThreadUsers[ThreadIndex];
		Workers.Add(Async(EAsyncExecution::Thread, [&Mapper, &StartBarrier, &ThreadUsers]()
		{
			StartBarrier.ArriveAndWait();
			for (int32 Allocation = 0; Allocation < AllocationsPerThread; ++Allocation)
			{
				ThreadUsers.Add(Mapper.AllocateNewUserId());
			}
		}));
	}
	for (TFuture<void>& Worker : Workers)
	{
		Worker.Wait();
	}

	TSet<int32> UniqueUserIds;
	for (const TArray<FPlatformUserId>& ThreadUsers : PerThreadUsers)
	{
		for (const FPlatformUserId User : ThreadUsers)
		{
			UniqueUserIds.Add(User.GetInternalId());
		}
	}

	constexpr int32 TotalAllocations = ThreadCount * AllocationsPerThread;
	TestEqual(TEXT("Every allocation returned a distinct user"), UniqueUserIds.Num(), TotalAllocations);
	for (int32 Offset = 1; Offset <= TotalAllocations; ++Offset)
	{
		if (!UniqueUserIds.Contains(AllocationTestUser(Offset).GetInternalId()))
		{
			AddError(FString::Printf(TEXT("Allocated users are not contiguous: user %d is missing"), AllocationTestUser(Offset).GetInternalId()));
			break;
		}
	}
	return true;
}

// AllocateNewInputDeviceId is safe to call from several threads.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocConcurrentDevicesTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Allocation.ConcurrentDeviceAllocationIsUnique",
	AllocationTestFlags)

bool FInputDeviceMapperAllocConcurrentDevicesTest::RunTest(const FString& /*Parameters*/)
{
	constexpr int32 ThreadCount = 4;
	constexpr int32 AllocationsPerThread = 200;

	FGenericPlatformInputDeviceMapper Mapper(true, false);
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(0), AllocationTestUser(0), EInputDeviceConnectionState::Connected);

	FAllocationTestStartBarrier StartBarrier(ThreadCount);
	TArray<TArray<FInputDeviceId>> PerThreadDevices;
	PerThreadDevices.SetNum(ThreadCount);

	TArray<TFuture<void>> Workers;
	for (int32 ThreadIndex = 0; ThreadIndex < ThreadCount; ++ThreadIndex)
	{
		TArray<FInputDeviceId>& ThreadDevices = PerThreadDevices[ThreadIndex];
		Workers.Add(Async(EAsyncExecution::Thread, [&Mapper, &StartBarrier, &ThreadDevices]()
		{
			StartBarrier.ArriveAndWait();
			for (int32 Allocation = 0; Allocation < AllocationsPerThread; ++Allocation)
			{
				ThreadDevices.Add(Mapper.AllocateNewInputDeviceId());
			}
		}));
	}
	for (TFuture<void>& Worker : Workers)
	{
		Worker.Wait();
	}

	TSet<int32> UniqueDeviceIds;
	int32 HighestDeviceId = 0;
	for (const TArray<FInputDeviceId>& ThreadDevices : PerThreadDevices)
	{
		for (const FInputDeviceId Device : ThreadDevices)
		{
			UniqueDeviceIds.Add(Device.GetId());
			HighestDeviceId = FMath::Max(HighestDeviceId, Device.GetId());
		}
	}

	constexpr int32 TotalAllocations = ThreadCount * AllocationsPerThread;
	TestEqual(TEXT("Every allocation returned a distinct device"), UniqueDeviceIds.Num(), TotalAllocations);
	TestEqual(TEXT("Allocated devices form one contiguous run"), HighestDeviceId, AllocationTestDevice(TotalAllocations).GetId());
	return true;
}

// Allocating up to the platform maximum (the primary user counts) is not an error. The over-maximum
// ensure is deliberately not exercised: an ensure walks the stack and breaks into an attached debugger.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocMaxUserBoundaryTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Allocation.AllocatingUpToMaxUserCountIsAllowed",
	AllocationTestFlags)

bool FInputDeviceMapperAllocMaxUserBoundaryTest::RunTest(const FString& /*Parameters*/)
{
	FAllocationTestMapper Mapper;
	Mapper.SetMaxUserCount(3);
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(0), AllocationTestUser(0), EInputDeviceConnectionState::Connected);

	Mapper.AllocateNewUserId();
	Mapper.AllocateNewUserId();

	TestEqual(TEXT("Primary plus two allocated users reaches the maximum"), Mapper.GetAllocatedUserCount(), 3);
	return true;
}

// The base implementation reads the input config; any working setup must provide a usable value.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocConfigSanityTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Config.PolicyAndMaxUserCountAreConfigured",
	AllocationTestFlags)

bool FInputDeviceMapperAllocConfigSanityTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	TestNotEqual(TEXT("A device mapping policy is configured"), Mapper.GetCurrentDeviceMappingPolicy(), EInputDeviceMappingPolicy::Invalid);
	TestTrue(TEXT("A positive max platform user count is configured"), Mapper.GetMaxPlatformUserCount() > 0);
	return true;
}

// A valid id that was never mapped reads as Unknown with no owner, which callers must be able to
// tell apart from INPUTDEVICEID_NONE (Invalid).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocUnmappedQueriesTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Query.UnmappedValidDevice",
	AllocationTestFlags)

bool FInputDeviceMapperAllocUnmappedQueriesTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);

	TestEqual(TEXT("Unmapped device has no owner"), Mapper.GetUserForInputDevice(AllocationTestDevice(0)), PLATFORMUSERID_NONE);
	TestEqual(TEXT("Unmapped device reads Unknown"), Mapper.GetInputDeviceConnectionState(AllocationTestDevice(0)), EInputDeviceConnectionState::Unknown);
	TestEqual(TEXT("INPUTDEVICEID_NONE reads Invalid"), Mapper.GetInputDeviceConnectionState(INPUTDEVICEID_NONE), EInputDeviceConnectionState::Invalid);
	TestFalse(TEXT("Unmapped device is not mapped to the unpaired user"), Mapper.IsInputDeviceMappedToUnpairedUser(AllocationTestDevice(0)));
	TestEqual(TEXT("Unknown user has no primary device"), Mapper.GetPrimaryInputDeviceForUser(AllocationTestUser(0)), INPUTDEVICEID_NONE);
	return true;
}

// Every query that fills an array resets it first. GetAllInputDevicesForUser returns 0 for a user
// with no devices; the header doc says INDEX_NONE, which the implementation never returns.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocOutArraysResetTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Query.OutArraysAreReset",
	AllocationTestFlags)

bool FInputDeviceMapperAllocOutArraysResetTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(0), AllocationTestUser(0), EInputDeviceConnectionState::Connected);

	const TArray<FInputDeviceId> StaleDevices = { AllocationTestDevice(90), AllocationTestDevice(91), AllocationTestDevice(92) };

	TArray<FInputDeviceId> Devices = StaleDevices;
	TestEqual(TEXT("GetAllInputDevicesForUser on a user without devices returns 0"), Mapper.GetAllInputDevicesForUser(AllocationTestUser(5), Devices), 0);
	TestEqual(TEXT("GetAllInputDevicesForUser reset the array"), Devices.Num(), 0);

	Devices = StaleDevices;
	TestEqual(TEXT("GetAllConnectedInputDevicesForUser returns only the user's device"), Mapper.GetAllConnectedInputDevicesForUser(AllocationTestUser(0), Devices), 1);
	TestFalse(TEXT("GetAllConnectedInputDevicesForUser reset the array"), Devices.Contains(AllocationTestDevice(90)));

	Devices = StaleDevices;
	TestEqual(TEXT("GetAllInputDevices returns the default and the test device"), Mapper.GetAllInputDevices(Devices), 2);
	TestFalse(TEXT("GetAllInputDevices reset the array"), Devices.Contains(AllocationTestDevice(90)));

	Devices = StaleDevices;
	TestEqual(TEXT("GetAllConnectedInputDevices returns the default and the test device"), Mapper.GetAllConnectedInputDevices(Devices), 2);
	TestFalse(TEXT("GetAllConnectedInputDevices reset the array"), Devices.Contains(AllocationTestDevice(90)));

	TArray<FPlatformUserId> Users = { AllocationTestUser(90) };
	TestEqual(TEXT("GetAllActiveUsers returns the primary and the test user"), Mapper.GetAllActiveUsers(Users), 2);
	TestFalse(TEXT("GetAllActiveUsers reset the array"), Users.Contains(AllocationTestUser(90)));
	return true;
}

// Device enumeration is first-map order, not id order, and a re-map does not reorder it.
// HandleInputDevicePolicyChanged pops devices in this order, so a change here changes which device
// lands on which user.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocEnumerationOrderTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Query.EnumerationIsFirstMapOrder",
	AllocationTestFlags)

bool FInputDeviceMapperAllocEnumerationOrderTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(5), AllocationTestUser(0), EInputDeviceConnectionState::Connected);
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(3), AllocationTestUser(0), EInputDeviceConnectionState::Connected);
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(4), AllocationTestUser(0), EInputDeviceConnectionState::Connected);
	Mapper.Internal_ChangeInputDeviceUserMapping(AllocationTestDevice(3), AllocationTestUser(1), AllocationTestUser(0));

	const TArray<FInputDeviceId> ExpectedOrder = { Mapper.GetDefaultInputDevice(), AllocationTestDevice(5), AllocationTestDevice(3), AllocationTestDevice(4) };

	TArray<FInputDeviceId> AllDevices;
	Mapper.GetAllInputDevices(AllDevices);
	TestTrue(TEXT("GetAllInputDevices returns first-map order"), AllDevices == ExpectedOrder);

	TArray<FInputDeviceId> ConnectedDevices;
	Mapper.GetAllConnectedInputDevices(ConnectedDevices);
	TestTrue(TEXT("GetAllConnectedInputDevices returns first-map order"), ConnectedDevices == ExpectedOrder);
	return true;
}

// The primary device is the lowest mapped id regardless of connection state, so a user's primary
// device can be a disconnected one while a connected device exists.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocPrimaryDeviceStateTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Query.PrimaryDeviceIgnoresConnectionState",
	AllocationTestFlags)

bool FInputDeviceMapperAllocPrimaryDeviceStateTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(1), AllocationTestUser(0), EInputDeviceConnectionState::Disconnected);
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(2), AllocationTestUser(0), EInputDeviceConnectionState::Connected);

	TestEqual(TEXT("Primary device is the lowest id even though it is disconnected"), Mapper.GetPrimaryInputDeviceForUser(AllocationTestUser(0)), AllocationTestDevice(1));
	return true;
}

// GetFirstPlatformUserWithNoInputDevice walks ALLOCATED users in allocation order. A disconnected
// device still counts as a device, and a user that only ever received devices through
// Internal_MapInputDeviceToUser is never offered, even after its devices move away.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocFirstUserWithNoDeviceTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Query.FirstUserWithNoInputDevice",
	AllocationTestFlags)

bool FInputDeviceMapperAllocFirstUserWithNoDeviceTest::RunTest(const FString& /*Parameters*/)
{
	FAllocationTestMapper Mapper;
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(0), AllocationTestUser(0), EInputDeviceConnectionState::Connected);
	TestEqual(TEXT("Nothing offered while every allocated user has a device"), Mapper.GetFirstPlatformUserWithNoInputDevice(), PLATFORMUSERID_NONE);

	const FPlatformUserId FirstUser = Mapper.AllocateNewUserId();
	const FPlatformUserId SecondUser = Mapper.AllocateNewUserId();
	TestEqual(TEXT("Users are offered in allocation order"), Mapper.GetFirstPlatformUserWithNoInputDevice(), FirstUser);

	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(1), FirstUser, EInputDeviceConnectionState::Connected);
	Mapper.Internal_SetInputDeviceConnectionState(AllocationTestDevice(1), EInputDeviceConnectionState::Disconnected);
	TestEqual(TEXT("A user with only a disconnected device is not offered"), Mapper.GetFirstPlatformUserWithNoInputDevice(), SecondUser);

	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(2), SecondUser, EInputDeviceConnectionState::Connected);
	TestEqual(TEXT("Nothing offered once every allocated user has a device"), Mapper.GetFirstPlatformUserWithNoInputDevice(), PLATFORMUSERID_NONE);

	Mapper.Internal_ChangeInputDeviceUserMapping(AllocationTestDevice(0), SecondUser, AllocationTestUser(0));
	TestEqual(TEXT("An emptied user that was never allocated is not offered"), Mapper.GetFirstPlatformUserWithNoInputDevice(), PLATFORMUSERID_NONE);
	return true;
}

// The generic mapper has no unpaired user: GetUserForUnpairedInputDevices is NONE, so NONE itself
// counts as "unpaired" and an ownerless device reports as mapped to the unpaired user.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocGenericUnpairedTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Unpaired.GenericHasNoUnpairedUser",
	AllocationTestFlags)

bool FInputDeviceMapperAllocGenericUnpairedTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);

	TestEqual(TEXT("Generic unpaired user is NONE"), Mapper.GetUserForUnpairedInputDevices(), PLATFORMUSERID_NONE);
	TestTrue(TEXT("NONE is the unpaired user on the generic mapper"), Mapper.IsUnpairedUserId(PLATFORMUSERID_NONE));
	TestFalse(TEXT("The primary user is not the unpaired user"), Mapper.IsUnpairedUserId(Mapper.GetPrimaryPlatformUser()));

	Mapper.Internal_SetInputDeviceConnectionState(AllocationTestDevice(0), EInputDeviceConnectionState::Connected);
	TestTrue(TEXT("Ownerless device is mapped to the unpaired user"), Mapper.IsInputDeviceMappedToUnpairedUser(AllocationTestDevice(0)));
	return true;
}

// A platform-provided unpaired user (as Xbox and Sony supply) receives ownerless devices, counts as
// an active user once it holds one, and is never offered as a free user for a new device.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocCustomUnpairedTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Unpaired.CustomUnpairedUser",
	AllocationTestFlags)

bool FInputDeviceMapperAllocCustomUnpairedTest::RunTest(const FString& /*Parameters*/)
{
	const FPlatformUserId UnpairedUser = AllocationTestUser(30);

	FAllocationTestMapper Mapper;
	Mapper.SetUnpairedUser(UnpairedUser);

	// Push the user allocator so the next allocation IS the unpaired user's id.
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(0), AllocationTestUser(29), EInputDeviceConnectionState::Connected);
	TestEqual(TEXT("The unpaired user's id was allocated"), Mapper.AllocateNewUserId(), UnpairedUser);
	TestEqual(TEXT("An allocated, empty unpaired user is not offered"), Mapper.GetFirstPlatformUserWithNoInputDevice(), PLATFORMUSERID_NONE);

	TestTrue(TEXT("The custom user is the unpaired user"), Mapper.IsUnpairedUserId(UnpairedUser));
	TestFalse(TEXT("NONE is no longer the unpaired user"), Mapper.IsUnpairedUserId(PLATFORMUSERID_NONE));

	Mapper.Internal_SetInputDeviceConnectionState(AllocationTestDevice(1), EInputDeviceConnectionState::Connected);
	TestEqual(TEXT("Ownerless device lands on the unpaired user"), Mapper.GetUserForInputDevice(AllocationTestDevice(1)), UnpairedUser);
	TestTrue(TEXT("Device reports as mapped to the unpaired user"), Mapper.IsInputDeviceMappedToUnpairedUser(AllocationTestDevice(1)));

	TArray<FPlatformUserId> ActiveUsers;
	Mapper.GetAllActiveUsers(ActiveUsers);
	TestTrue(TEXT("The unpaired user counts as active while it holds a device"), ActiveUsers.Contains(UnpairedUser));

	// A device explicitly mapped to NONE is ownerless too, and falls back on its next state change.
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(2), PLATFORMUSERID_NONE, EInputDeviceConnectionState::Disconnected);
	Mapper.Internal_SetInputDeviceConnectionState(AllocationTestDevice(2), EInputDeviceConnectionState::Connected);
	TestEqual(TEXT("Device mapped to NONE falls back to the unpaired user"), Mapper.GetUserForInputDevice(AllocationTestDevice(2)), UnpairedUser);
	return true;
}

// With bUnpairInputDevicesWhenLoggingOut, a logout moves every device of that user to the unpaired
// user. Without it, and on login, the mapping is untouched.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocLogoutUnpairTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Login.LogoutUnpairsDevicesWhenEnabled",
	AllocationTestFlags)

bool FInputDeviceMapperAllocLogoutUnpairTest::RunTest(const FString& /*Parameters*/)
{
	const FPlatformUserId UnpairedUser = AllocationTestUser(30);
	const FPlatformUserId LoggingOutUser = AllocationTestUser(5);

	FAllocationTestMapper Mapper;
	Mapper.SetUnpairedUser(UnpairedUser);
	Mapper.SetUnpairInputDevicesWhenLoggingOut(true);
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(1), LoggingOutUser, EInputDeviceConnectionState::Connected);
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(2), LoggingOutUser, EInputDeviceConnectionState::Disconnected);

	Mapper.SimulateLoginChange(/*bLoggedIn*/ true, LoggingOutUser.GetInternalId());
	TestEqual(TEXT("A login does not move devices"), Mapper.GetUserForInputDevice(AllocationTestDevice(1)), LoggingOutUser);

	Mapper.SimulateLoginChange(/*bLoggedIn*/ false, LoggingOutUser.GetInternalId());
	TestEqual(TEXT("Connected device moved to the unpaired user"), Mapper.GetUserForInputDevice(AllocationTestDevice(1)), UnpairedUser);
	TestEqual(TEXT("Disconnected device moved to the unpaired user"), Mapper.GetUserForInputDevice(AllocationTestDevice(2)), UnpairedUser);
	TestEqual(TEXT("Moving the owner keeps the connection state"), Mapper.GetInputDeviceConnectionState(AllocationTestDevice(2)), EInputDeviceConnectionState::Disconnected);

	TArray<FInputDeviceId> LoggedOutUserDevices;
	TestEqual(TEXT("The logged-out user owns no devices"), Mapper.GetAllInputDevicesForUser(LoggingOutUser, LoggedOutUserDevices), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocLogoutKeepsDevicesTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Login.LogoutKeepsDevicesWhenDisabled",
	AllocationTestFlags)

bool FInputDeviceMapperAllocLogoutKeepsDevicesTest::RunTest(const FString& /*Parameters*/)
{
	const FPlatformUserId LoggingOutUser = AllocationTestUser(5);

	FAllocationTestMapper Mapper;
	Mapper.SetUnpairedUser(AllocationTestUser(30));
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(1), LoggingOutUser, EInputDeviceConnectionState::Connected);

	Mapper.SimulateLoginChange(/*bLoggedIn*/ false, LoggingOutUser.GetInternalId());
	TestEqual(TEXT("Device stays with the logged-out user"), Mapper.GetUserForInputDevice(AllocationTestDevice(1)), LoggingOutUser);
	return true;
}

// Every branch of the legacy ControllerId -> (user, device) remap. Remap never maps a device, so
// none of these calls broadcast.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocRemapControllerIdTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Legacy.RemapControllerIdBranches",
	AllocationTestFlags)

bool FInputDeviceMapperAllocRemapControllerIdTest::RunTest(const FString& /*Parameters*/)
{
	{
		FGenericPlatformInputDeviceMapper Mapper(/*bUsingControllerIdAsUserId*/ false, false);
		FPlatformUserId User = AllocationTestUser(1);
		FInputDeviceId Device = AllocationTestDevice(1);
		TestFalse(TEXT("Without ControllerId-as-UserId the remap fails"), Mapper.RemapControllerIdToPlatformUserAndDevice(AllocationTestDevice(10).GetId(), User, Device));
		TestEqual(TEXT("A failed remap leaves the user untouched"), User, AllocationTestUser(1));
		TestEqual(TEXT("A failed remap leaves the device untouched"), Device, AllocationTestDevice(1));
	}

	FAllocationTestMapper Mapper;
	Mapper.SetCreateUniqueUserForEachDevice(false);

	{
		const int32 ControllerId = AllocationTestDevice(10).GetId();
		FPlatformUserId User = AllocationTestUser(11);
		FInputDeviceId Device = INPUTDEVICEID_NONE;
		TestTrue(TEXT("Distinct valid controller and user remap"), Mapper.RemapControllerIdToPlatformUserAndDevice(ControllerId, User, Device));
		TestEqual(TEXT("Distinct pair: device is the controller id"), Device.GetId(), ControllerId);
		TestEqual(TEXT("Distinct pair: user is kept"), User, AllocationTestUser(11));
	}
	{
		const int32 ControllerId = AllocationTestUser(15).GetInternalId();
		FPlatformUserId User = AllocationTestUser(15);
		FInputDeviceId Device = INPUTDEVICEID_NONE;
		TestTrue(TEXT("Equal controller and user remap"), Mapper.RemapControllerIdToPlatformUserAndDevice(ControllerId, User, Device));
		TestEqual(TEXT("Equal pair: device is the controller id"), Device.GetId(), ControllerId);
		TestEqual(TEXT("Equal pair: user is kept"), User, AllocationTestUser(15));
	}
	{
		Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(12), AllocationTestUser(12), EInputDeviceConnectionState::Connected);
		FPlatformUserId User = PLATFORMUSERID_NONE;
		FInputDeviceId Device = INPUTDEVICEID_NONE;
		TestTrue(TEXT("Mapped controller without a user remaps"), Mapper.RemapControllerIdToPlatformUserAndDevice(AllocationTestDevice(12).GetId(), User, Device));
		TestEqual(TEXT("Mapped controller: user is the device's owner"), User, AllocationTestUser(12));
	}
	{
		const int32 ControllerId = AllocationTestDevice(13).GetId();
		const int32 AllocatedCountBefore = Mapper.GetAllocatedUserCount();
		FPlatformUserId User = PLATFORMUSERID_NONE;
		FInputDeviceId Device = INPUTDEVICEID_NONE;
		TestTrue(TEXT("Unmapped controller without a user remaps"), Mapper.RemapControllerIdToPlatformUserAndDevice(ControllerId, User, Device));
		TestEqual(TEXT("Unmapped controller: user mirrors the controller id"), User.GetInternalId(), ControllerId);
		TestEqual(TEXT("Unmapped controller: the user is tracked as allocated"), Mapper.GetAllocatedUserCount(), AllocatedCountBefore + 1);
		TestEqual(TEXT("Remap does not map the device"), Mapper.GetInputDeviceConnectionState(Device), EInputDeviceConnectionState::Unknown);
	}
	{
		FPlatformUserId User = AllocationTestUser(14);
		FInputDeviceId Device = INPUTDEVICEID_NONE;
		TestTrue(TEXT("Negative controller with a valid user remaps"), Mapper.RemapControllerIdToPlatformUserAndDevice(INDEX_NONE, User, Device));
		TestEqual(TEXT("Negative controller: device mirrors the user id"), Device.GetId(), AllocationTestUser(14).GetInternalId());
	}
	{
		FPlatformUserId User = PLATFORMUSERID_NONE;
		FInputDeviceId Device = INPUTDEVICEID_NONE;
		TestFalse(TEXT("Negative controller without a user fails"), Mapper.RemapControllerIdToPlatformUserAndDevice(INDEX_NONE, User, Device));
	}
	return true;
}

// KNOWN BUG: the legacy remap turns ControllerId 0 into FInputDeviceId 0, which is the default
// (keyboard/mouse) device. Linux passes the first gamepad's index here and then maps and registers
// that device id, so the first gamepad shares its id with the keyboard and mouse.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocControllerZeroAliasTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.KnownBug.ControllerZeroDoesNotAliasDefaultDevice",
	AllocationKnownBugTestFlags)

bool FInputDeviceMapperAllocControllerZeroAliasTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);

	FPlatformUserId User = PLATFORMUSERID_NONE;
	FInputDeviceId Device = INPUTDEVICEID_NONE;
	Mapper.RemapControllerIdToPlatformUserAndDevice(0, User, Device);
	TestNotEqual(TEXT("Controller 0 does not resolve to the default keyboard/mouse device"), Device, Mapper.GetDefaultInputDevice());
	return true;
}

// KNOWN BUG: the legacy remap fabricates a device id from the ControllerId without advancing the
// device allocator, so AllocateNewInputDeviceId can hand out the same id to another device.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocRemapReservesDeviceTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.KnownBug.RemapReservesDeviceId",
	AllocationKnownBugTestFlags)

bool FInputDeviceMapperAllocRemapReservesDeviceTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(0), AllocationTestUser(0), EInputDeviceConnectionState::Connected);

	FPlatformUserId User = AllocationTestUser(1);
	FInputDeviceId RemappedDevice = INPUTDEVICEID_NONE;
	Mapper.RemapControllerIdToPlatformUserAndDevice(AllocationTestDevice(1).GetId(), User, RemappedDevice);

	TestNotEqual(TEXT("Allocated device id differs from the remap's device id"), Mapper.AllocateNewInputDeviceId(), RemappedDevice);
	return true;
}

// KNOWN BUG: with ShouldCreateUniqueUserForEachDevice (the default on non-desktop platforms through
// UseManagedPlatformLogin), the legacy remap allocates a NEW user on every call for the same
// unmapped controller, because nothing records the result. The generic message-handler shims call
// it once per legacy input event.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocUniqueUserPerCallTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.KnownBug.UniqueUserRemapIsStablePerController",
	AllocationKnownBugTestFlags)

bool FInputDeviceMapperAllocUniqueUserPerCallTest::RunTest(const FString& /*Parameters*/)
{
	FAllocationTestMapper Mapper;
	Mapper.SetCreateUniqueUserForEachDevice(true);
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(0), AllocationTestUser(0), EInputDeviceConnectionState::Connected);
	const int32 AllocatedCountBefore = Mapper.GetAllocatedUserCount();

	const int32 ControllerId = AllocationTestDevice(20).GetId();
	FPlatformUserId FirstUser = PLATFORMUSERID_NONE;
	FPlatformUserId SecondUser = PLATFORMUSERID_NONE;
	FInputDeviceId Device = INPUTDEVICEID_NONE;
	Mapper.RemapControllerIdToPlatformUserAndDevice(ControllerId, FirstUser, Device);
	Mapper.RemapControllerIdToPlatformUserAndDevice(ControllerId, SecondUser, Device);

	TestEqual(TEXT("The same controller resolves to the same user on every call"), SecondUser, FirstUser);
	TestEqual(TEXT("At most one user was allocated for one controller"), Mapper.GetAllocatedUserCount(), AllocatedCountBefore + 1);
	return true;
}

// The legacy user-index conversions are a 1:1 mapping when ControllerId-as-UserId is on and report
// INDEX_NONE when it is off. GetPlatformUserForUserIndex with it off hits checkNoEntry and is not tested.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocUserIndexRoundTripTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Legacy.UserIndexRoundTrip",
	AllocationTestFlags)

bool FInputDeviceMapperAllocUserIndexRoundTripTest::RunTest(const FString& /*Parameters*/)
{
	FGenericPlatformInputDeviceMapper Mapper(true, false);
	TestEqual(TEXT("User index maps to the same platform user"), Mapper.GetPlatformUserForUserIndex(AllocationTestUser(3).GetInternalId()), AllocationTestUser(3));
	TestEqual(TEXT("Platform user maps back to the same index"), Mapper.GetUserIndexForPlatformUser(AllocationTestUser(3)), AllocationTestUser(3).GetInternalId());
	TestEqual(TEXT("NONE maps to INDEX_NONE"), Mapper.GetUserIndexForPlatformUser(PLATFORMUSERID_NONE), INDEX_NONE);

	FGenericPlatformInputDeviceMapper NonLegacyMapper(/*bUsingControllerIdAsUserId*/ false, false);
	int32 ControllerId = 7;
	TestFalse(TEXT("Without ControllerId-as-UserId there is no controller id"), NonLegacyMapper.RemapUserAndDeviceToControllerId(AllocationTestUser(3), ControllerId));
	TestEqual(TEXT("Without ControllerId-as-UserId the user index is INDEX_NONE"), NonLegacyMapper.GetUserIndexForPlatformUser(AllocationTestUser(3)), INDEX_NONE);
	return true;
}

// PrimaryUserSharesKeyboardAndFirstGamepad: the primary user takes the keyboard plus the first
// gamepad, then each further gamepad goes to the first allocated user without a device, allocating
// a new one when there is none. The policy is a process-wide config value with no test seam, so the
// test skips under any other policy.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceMapperAllocSharedPrimaryPolicyTest,
	"System.Runtime.ApplicationCore.InputDeviceMapper.Policy.PrimaryUserSharesKeyboardAndFirstGamepad",
	AllocationTestFlags)

bool FInputDeviceMapperAllocSharedPrimaryPolicyTest::RunTest(const FString& /*Parameters*/)
{
	FAllocationTestMapper Mapper;
	if (Mapper.GetCurrentDeviceMappingPolicy() != EInputDeviceMappingPolicy::PrimaryUserSharesKeyboardAndFirstGamepad)
	{
		AddInfo(TEXT("Skipped: the configured device mapping policy is not PrimaryUserSharesKeyboardAndFirstGamepad."));
		return true;
	}

	const FPlatformUserId PrimaryUser = Mapper.GetPrimaryPlatformUser();

	// Push the user allocator into this file's range so allocated users never collide with real ones.
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(0), AllocationTestUser(0), EInputDeviceConnectionState::Connected);

	TestEqual(TEXT("With only the keyboard, the first gamepad goes to the primary user"), Mapper.GetPlatformUserForNewlyConnectedDevice(), PrimaryUser);
	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(1), PrimaryUser, EInputDeviceConnectionState::Connected);

	const FPlatformUserId SecondPadUser = Mapper.GetPlatformUserForNewlyConnectedDevice();
	TestEqual(TEXT("The second gamepad gets a newly allocated user"), SecondPadUser, AllocationTestUser(1));
	TestEqual(TEXT("Asking again before mapping offers the same empty user"), Mapper.GetPlatformUserForNewlyConnectedDevice(), SecondPadUser);

	Mapper.Internal_MapInputDeviceToUser(AllocationTestDevice(2), SecondPadUser, EInputDeviceConnectionState::Connected);
	const FPlatformUserId ThirdPadUser = Mapper.GetPlatformUserForNewlyConnectedDevice(/*InUserId*/ 5);
	TestEqual(TEXT("The third gamepad gets the next new user and InUserId is ignored"), ThirdPadUser, AllocationTestUser(2));

	Mapper.Internal_SetInputDeviceConnectionState(AllocationTestDevice(2), EInputDeviceConnectionState::Disconnected);
	const FPlatformUserId AfterDisconnectUser = Mapper.GetPlatformUserForNewlyConnectedDevice();
	TestNotEqual(TEXT("A user whose only gamepad disconnected is not offered"), AfterDisconnectUser, SecondPadUser);
	TestEqual(TEXT("The allocated, still-empty user is offered instead"), AfterDisconnectUser, ThirdPadUser);
	return true;
}

#undef UE_INPUTDEVICEMAPPER_ENABLE_KNOWN_BUG_TESTS

#endif // WITH_DEV_AUTOMATION_TESTS
