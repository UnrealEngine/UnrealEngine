// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GenericPlatform/InputDeviceRegistry.h"

#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "Logging/StructuredLog.h"
#include "Misc/AutomationTest.h"
#include "Misc/FeedbackContext.h"
#include "Misc/Optional.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"
#include "UObject/NameTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

// Tests named KnownBug* pin a bug: they assert today's behavior, so they pass and the suite stays
// green. When the bug is fixed they fail on purpose; each comment says how to flip the assertion.

// Coverage for how other code sees FInputDeviceRegistry: the non-shipping Input.Devices.* console
// commands, and the device mapper's "hardware info available" decision, which is made from
// FindDescriptor. Mapper tests construct their own FGenericPlatformInputDeviceMapper so the platform
// mapper's state is never touched, but the mapper's connection delegates are static and shared, so
// every test uses device/user ids in a range of its own and filters records to those ids.

namespace UE::InputDeviceRegistryInteropTest::Private
{
	// Clear of real devices/users and of the other suites' ranges (mapper 900/user 40, registry 1200,
	// extended registry 1500, mapper allocation 2000/user 200, mapper delegates 3000/user 300).
	constexpr int32 RegistryInteropDeviceIdBase = 1600;
	constexpr int32 RegistryInteropUserIdBase   = 70;

	// Program context only. In an editor or client, UInputDeviceSubsystem listens to the registry
	// delegate and stores the most recently used hardware device. Removing a test device does not undo
	// that state, so the synthetic devices would leak into the live subsystem after the test ends.
	constexpr EAutomationTestFlags RegistryInteropTestFlags = EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;

	// For tests that clear every simulated descriptor in the process.
	constexpr EAutomationTestFlags RegistryInteropProcessWideTestFlags = EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;

	// The only known-bug test here writes a simulation onto device 0, which an editor or client owns,
	// so it runs in program context only.
	constexpr EAutomationTestFlags RegistryInteropKnownBugTestFlags = EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;

	FInputDeviceId RegistryInteropDevice(int32 Offset)
	{
		return FInputDeviceId::CreateFromInternalId(RegistryInteropDeviceIdBase + Offset);
	}

	FPlatformUserId RegistryInteropUser(int32 Offset)
	{
		return FPlatformUserId::CreateFromInternalId(RegistryInteropUserIdBase + Offset);
	}

	FInputDeviceDescriptor MakeRegistryInteropDescriptor(const FInputDeviceId DeviceId, const FName InputDeviceName, const FName HardwareDeviceIdentifier)
	{
		FInputDeviceDescriptor Descriptor;
		Descriptor.HardwareDeviceHandle     = DeviceId;
		Descriptor.InputDeviceName          = InputDeviceName;
		Descriptor.HardwareDeviceIdentifier = HardwareDeviceIdentifier;
		return Descriptor;
	}

	/** Removes every tracked device's real and simulated descriptor on destruction. */
	struct FScopedRegistryInteropCleanup
	{
		~FScopedRegistryInteropCleanup()
		{
			for (const FInputDeviceId DeviceId : DeviceIds)
			{
				FInputDeviceRegistry::RemoveDevice(DeviceId);
#if !UE_BUILD_SHIPPING
				FInputDeviceRegistry::ClearSimulatedDescriptor(DeviceId);
#endif
			}
#if !UE_BUILD_SHIPPING
			for (const FInputDeviceId DeviceId : SimulatedOnlyDeviceIds)
			{
				FInputDeviceRegistry::ClearSimulatedDescriptor(DeviceId);
			}
#endif
		}

		void Track(const FInputDeviceId DeviceId)
		{
			DeviceIds.AddUnique(DeviceId);
		}

		/** For ids a live process may own (device 0): only the simulation is cleared, never the real descriptor. */
		void TrackSimulatedOnly(const FInputDeviceId DeviceId)
		{
			SimulatedOnlyDeviceIds.AddUnique(DeviceId);
		}

		TArray<FInputDeviceId> DeviceIds;
		TArray<FInputDeviceId> SimulatedOnlyDeviceIds;
	};

	/** Counts descriptor-changed broadcasts per device. Thread-safe. */
	class FScopedRegistryInteropListener
	{
	public:
		FScopedRegistryInteropListener()
		{
			Handle = FInputDeviceRegistry::OnInputDeviceDescriptorChanged().AddLambda(
				[this](const FInputDeviceDescriptor& NewDescriptor)
				{
					FScopeLock Lock(&RecordsLock);
					Records.Add(NewDescriptor);
				});
		}

		~FScopedRegistryInteropListener()
		{
			FInputDeviceRegistry::OnInputDeviceDescriptorChanged().Remove(Handle);
		}

		int32 NumRecordsForDevice(const FInputDeviceId DeviceId) const
		{
			FScopeLock Lock(&RecordsLock);
			int32 Count = 0;
			for (const FInputDeviceDescriptor& Record : Records)
			{
				Count += (Record.HardwareDeviceHandle == DeviceId) ? 1 : 0;
			}
			return Count;
		}

	private:
		mutable FCriticalSection       RecordsLock;
		TArray<FInputDeviceDescriptor> Records;
		FDelegateHandle                Handle;
	};

	/**
	 * Records the mapper's game-thread connection delegates for one device, in arrival order, so tests
	 * can check both whether hardware info was announced and that it came before the connection change.
	 */
	class FScopedHardwareInfoListener
	{
	public:
		enum class ERecordKind : uint8
		{
			HardwareInfoAvailable,
			ConnectionChange,
		};

		struct FRecord
		{
			ERecordKind                 Kind            = ERecordKind::ConnectionChange;
			EInputDeviceConnectionState ConnectionState = EInputDeviceConnectionState::Unknown;
			FPlatformUserId             PlatformUser;
		};

		FScopedHardwareInfoListener(IPlatformInputDeviceMapper& InMapper, const FInputDeviceId InWatchedDevice)
			: Mapper(InMapper)
			, WatchedDevice(InWatchedDevice)
		{
			HardwareInfoHandle = Mapper.GetOnInputDeviceHardwareInfoAvailable().AddLambda(
				[this](EInputDeviceConnectionState NewState, FPlatformUserId PlatformUser, FInputDeviceId InputDevice)
				{
					AddRecord(ERecordKind::HardwareInfoAvailable, NewState, PlatformUser, InputDevice);
				});
			ConnectionHandle = Mapper.GetOnInputDeviceConnectionChange().AddLambda(
				[this](EInputDeviceConnectionState NewState, FPlatformUserId PlatformUser, FInputDeviceId InputDevice)
				{
					AddRecord(ERecordKind::ConnectionChange, NewState, PlatformUser, InputDevice);
				});
		}

		~FScopedHardwareInfoListener()
		{
			Mapper.GetOnInputDeviceHardwareInfoAvailable().Remove(HardwareInfoHandle);
			Mapper.GetOnInputDeviceConnectionChange().Remove(ConnectionHandle);
		}

		TArray<FRecord> GetRecords() const
		{
			FScopeLock Lock(&RecordsLock);
			return Records;
		}

		int32 NumRecordsOfKind(const ERecordKind Kind) const
		{
			FScopeLock Lock(&RecordsLock);
			int32 Count = 0;
			for (const FRecord& Record : Records)
			{
				Count += (Record.Kind == Kind) ? 1 : 0;
			}
			return Count;
		}

	private:
		void AddRecord(const ERecordKind Kind, const EInputDeviceConnectionState NewState, const FPlatformUserId PlatformUser, const FInputDeviceId InputDevice)
		{
			if (InputDevice != WatchedDevice)
			{
				return;
			}
			FScopeLock Lock(&RecordsLock);
			Records.Add(FRecord{ Kind, NewState, PlatformUser });
		}

		IPlatformInputDeviceMapper& Mapper;
		const FInputDeviceId        WatchedDevice;
		mutable FCriticalSection    RecordsLock;
		TArray<FRecord>             Records;
		FDelegateHandle             HardwareInfoHandle;
		FDelegateHandle             ConnectionHandle;
	};

	/**
	 * Routes Display/Warning/Error output straight to GLog for the scope, for tests that must make the
	 * registry log at Display (LogRegistryContents, Input.Devices.List). Those verbosities go through
	 * GWarn, which also prints them to the console; this keeps them out of the test run's stdout while
	 * GLog, and with it the automation framework's capture that the expected-message checks read,
	 * still receives every line.
	 */
	struct FScopedRegistryInteropMuteConsole
	{
		FScopedRegistryInteropMuteConsole()
			: SavedWarn(GWarn)
		{
			GWarn = &GLogOnly;
		}

		~FScopedRegistryInteropMuteConsole()
		{
			GWarn = SavedWarn;
		}

		FScopedRegistryInteropMuteConsole(const FScopedRegistryInteropMuteConsole&) = delete;
		FScopedRegistryInteropMuteConsole& operator=(const FScopedRegistryInteropMuteConsole&) = delete;

	private:
		class FGLogOnlyContext final : public FFeedbackContext
		{
		public:
			virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
			{
				GLog->Serialize(V, Verbosity, Category);
			}

			virtual void SerializeRecord(const UE::FLogRecord& Record) override
			{
				GLog->SerializeRecord(Record);
			}
		};

		FGLogOnlyContext GLogOnly;
		FFeedbackContext* SavedWarn = nullptr;
	};

	/** Runs the mapper's deferred game-thread broadcasts that a worker-thread map queued. */
	void FlushRegistryInteropGameThreadTasks()
	{
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	}

	bool RunRegistryInteropConsoleCommand(const TCHAR* Command)
	{
		return IConsoleManager::Get().ProcessUserConsoleInput(Command, *GLog, nullptr);
	}
}

using namespace UE::InputDeviceRegistryInteropTest::Private;

#if !UE_BUILD_SHIPPING

// Input.Devices.SetDeviceDesc <Id> <Name>::<Identifier> must install exactly that simulated descriptor.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryInteropSetDeviceDescTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Console.SetDeviceDescSetsSimulated",
	RegistryInteropTestFlags)

bool FInputDeviceRegistryInteropSetDeviceDescTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryInteropCleanup Cleanup;
	const FInputDeviceId Device = RegistryInteropDevice(0);
	Cleanup.Track(Device);

	TestNotNull(TEXT("The SetDeviceDesc command is registered"), IConsoleManager::Get().FindConsoleObject(TEXT("Input.Devices.SetDeviceDesc")));
	TestTrue(TEXT("The command was handled"), RunRegistryInteropConsoleCommand(TEXT("Input.Devices.SetDeviceDesc 1600 RegistryInteropIface::RegistryInterop_Pad")));

	const TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(Device);
	TestTrue(TEXT("The command installed the parsed descriptor"),
		Found.IsSet() && Found.GetValue() == MakeRegistryInteropDescriptor(Device, "RegistryInteropIface", "RegistryInterop_Pad"));
	return true;
}

// Missing arguments, a negative id and a missing "::" separator must each warn and change nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryInteropSetDeviceDescRejectsTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Console.SetDeviceDescRejectsBadInput",
	RegistryInteropTestFlags)

bool FInputDeviceRegistryInteropSetDeviceDescRejectsTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryInteropCleanup Cleanup;
	const FInputDeviceId Device = RegistryInteropDevice(1);
	Cleanup.Track(Device);

	AddExpectedErrorPlain(TEXT("Input.Devices.SetDeviceDesc: expected 2 arguments"), EAutomationExpectedErrorFlags::Contains, 2);
	AddExpectedErrorPlain(TEXT("Input.Devices.SetDeviceDesc: DeviceId '-5' is not valid"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("is not in the expected format"), EAutomationExpectedErrorFlags::Contains, 1);

	RunRegistryInteropConsoleCommand(TEXT("Input.Devices.SetDeviceDesc"));
	RunRegistryInteropConsoleCommand(TEXT("Input.Devices.SetDeviceDesc 1601"));
	RunRegistryInteropConsoleCommand(TEXT("Input.Devices.SetDeviceDesc -5 RegistryInteropIface::RegistryInterop_Pad"));
	RunRegistryInteropConsoleCommand(TEXT("Input.Devices.SetDeviceDesc 1601 RegistryInterop_NoSeparator"));

	TestFalse(TEXT("No rejected command installed a simulation"), FInputDeviceRegistry::FindDescriptor(Device).IsSet());
	TestFalse(TEXT("The negative id has no simulation"), FInputDeviceRegistry::FindDescriptor(FInputDeviceId::CreateFromInternalId(-5)).IsSet());
	return true;
}

// KNOWN BUG, pinned: this test asserts today's behavior and passes. The device id is parsed with
// FCString::Atoi, so a non-numeric id becomes 0 and silently simulates the primary device, and trailing
// garbage is ignored. When the parser rejects both, this test fails: change it to require that device 0
// is unchanged and that the id with trailing characters stores nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryInteropNonNumericIdTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Console.KnownBugSetDeviceDescParsesIdWithAtoi",
	RegistryInteropKnownBugTestFlags)

bool FInputDeviceRegistryInteropNonNumericIdTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryInteropCleanup Cleanup;
	const FInputDeviceId DeviceZero    = FInputDeviceId::CreateFromInternalId(0);
	const FInputDeviceId TrailingGarbage = RegistryInteropDevice(2);
	Cleanup.TrackSimulatedOnly(DeviceZero);
	Cleanup.Track(TrailingGarbage);

	RunRegistryInteropConsoleCommand(TEXT("Input.Devices.SetDeviceDesc RegistryInteropNotANumber RegistryInteropIface::RegistryInterop_Pad"));
	RunRegistryInteropConsoleCommand(TEXT("Input.Devices.SetDeviceDesc 1602x RegistryInteropIface::RegistryInterop_Pad"));

	const auto IsSimulatedPad = [](const TOptional<FInputDeviceDescriptor>& Found)
	{
		return Found.IsSet()
			&& Found.GetValue().InputDeviceName == FName("RegistryInteropIface")
			&& Found.GetValue().HardwareDeviceIdentifier == FName("RegistryInterop_Pad");
	};
	TestTrue(TEXT("Known bug: a non-numeric id simulates device 0"), IsSimulatedPad(FInputDeviceRegistry::FindDescriptor(DeviceZero)));
	TestTrue(TEXT("Known bug: an id with trailing characters is accepted"), IsSimulatedPad(FInputDeviceRegistry::FindDescriptor(TrailingGarbage)));
	return true;
}

// The pair is split on the FIRST "::", so the identifier keeps any later separators, and an empty
// interface name becomes NAME_None. Pins today's parsing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryInteropSplitTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Console.SetDeviceDescSplitsOnFirstSeparator",
	RegistryInteropTestFlags)

bool FInputDeviceRegistryInteropSplitTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryInteropCleanup Cleanup;
	const FInputDeviceId NestedSeparator = RegistryInteropDevice(3);
	const FInputDeviceId EmptyName       = RegistryInteropDevice(4);
	Cleanup.Track(NestedSeparator);
	Cleanup.Track(EmptyName);

	RunRegistryInteropConsoleCommand(TEXT("Input.Devices.SetDeviceDesc 1603 RegistryInteropSplitA::RegistryInteropSplitB::RegistryInteropSplitC"));
	RunRegistryInteropConsoleCommand(TEXT("Input.Devices.SetDeviceDesc 1604 ::RegistryInterop_NoName"));

	const TOptional<FInputDeviceDescriptor> Nested = FInputDeviceRegistry::FindDescriptor(NestedSeparator);
	TestTrue(TEXT("Only the first separator splits"),
		Nested.IsSet() && Nested.GetValue() == MakeRegistryInteropDescriptor(NestedSeparator, "RegistryInteropSplitA", "RegistryInteropSplitB::RegistryInteropSplitC"));

	const TOptional<FInputDeviceDescriptor> NoName = FInputDeviceRegistry::FindDescriptor(EmptyName);
	TestTrue(TEXT("An empty interface name is accepted as NAME_None"),
		NoName.IsSet() && NoName.GetValue() == MakeRegistryInteropDescriptor(EmptyName, NAME_None, "RegistryInterop_NoName"));
	return true;
}

// ClearSimulatedDescriptor <Id> restores the real descriptor and validates its id; ClearAllSimulatedDescriptors
// drops every simulation.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryInteropClearCommandsTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Console.ClearCommands",
	RegistryInteropProcessWideTestFlags)

bool FInputDeviceRegistryInteropClearCommandsTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryInteropCleanup Cleanup;
	const FInputDeviceId Shadowed   = RegistryInteropDevice(5);
	const FInputDeviceId Standalone = RegistryInteropDevice(6);
	Cleanup.Track(Shadowed);
	Cleanup.Track(Standalone);

	AddExpectedErrorPlain(TEXT("Input.Devices.ClearSimulatedDescriptor: expected 1 argument"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedErrorPlain(TEXT("Input.Devices.ClearSimulatedDescriptor: DeviceId '-1' is not valid"), EAutomationExpectedErrorFlags::Contains, 1);

	const FInputDeviceDescriptor Real = MakeRegistryInteropDescriptor(Shadowed, "RegistryInteropIface", "RegistryInterop_ClearReal");
	FInputDeviceRegistry::RegisterDevice(Real);
	FInputDeviceRegistry::SetSimulatedDescriptor(Shadowed, MakeRegistryInteropDescriptor(Shadowed, "RegistryInteropSim", "RegistryInterop_ClearShadow"));
	FInputDeviceRegistry::SetSimulatedDescriptor(Standalone, MakeRegistryInteropDescriptor(Standalone, "RegistryInteropSim", "RegistryInterop_ClearStandalone"));

	RunRegistryInteropConsoleCommand(TEXT("Input.Devices.ClearSimulatedDescriptor"));
	RunRegistryInteropConsoleCommand(TEXT("Input.Devices.ClearSimulatedDescriptor -1"));
	RunRegistryInteropConsoleCommand(TEXT("Input.Devices.ClearSimulatedDescriptor 1605"));

	const TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(Shadowed);
	TestTrue(TEXT("Clearing by id restores the real descriptor"), Found.IsSet() && Found.GetValue() == Real);
	TestTrue(TEXT("Clearing one id leaves the other simulation"), FInputDeviceRegistry::FindDescriptor(Standalone).IsSet());

	RunRegistryInteropConsoleCommand(TEXT("Input.Devices.ClearAllSimulatedDescriptors"));
	TestFalse(TEXT("ClearAll drops the remaining simulation"), FInputDeviceRegistry::FindDescriptor(Standalone).IsSet());
	return true;
}

#endif // !UE_BUILD_SHIPPING

// Input.Devices.List is available in every build; it must reach LogRegistryContents.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryInteropListCommandTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Console.ListRuns",
	RegistryInteropTestFlags)

bool FInputDeviceRegistryInteropListCommandTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryInteropCleanup Cleanup;
	const FInputDeviceId Device = RegistryInteropDevice(7);
	Cleanup.Track(Device);
	FInputDeviceRegistry::RegisterDevice(MakeRegistryInteropDescriptor(Device, "RegistryInteropIface", "RegistryInterop_Listed"));

	AddExpectedMessagePlain(TEXT("Input Device Registry contents:"), EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("DeviceId=1607 InputDeviceName=RegistryInteropIface"), EAutomationExpectedMessageFlags::Contains, 1);

	FScopedRegistryInteropMuteConsole MuteConsole;
	TestTrue(TEXT("The List command was handled"), RunRegistryInteropConsoleCommand(TEXT("Input.Devices.List")));
	return true;
}

// A device whose descriptor is registered before it connects gets OnInputDeviceHardwareInfoAvailable,
// and it arrives before the connection change.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryInteropHardwareInfoFiresTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Mapper.HardwareInfoFiresWhenDescriptorRegisteredFirst",
	RegistryInteropTestFlags)

bool FInputDeviceRegistryInteropHardwareInfoFiresTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryInteropCleanup Cleanup;
	const FInputDeviceId Device = RegistryInteropDevice(10);
	const FPlatformUserId User  = RegistryInteropUser(0);
	Cleanup.Track(Device);

	FGenericPlatformInputDeviceMapper Mapper(true, false);
	FScopedHardwareInfoListener Listener(Mapper, Device);

	FInputDeviceRegistry::RegisterDevice(MakeRegistryInteropDescriptor(Device, "RegistryInteropIface", "RegistryInterop_Connected"));
	Mapper.Internal_MapInputDeviceToUser(Device, User, EInputDeviceConnectionState::Connected);
	FlushRegistryInteropGameThreadTasks();

	const TArray<FScopedHardwareInfoListener::FRecord> Records = Listener.GetRecords();
	TestEqual(TEXT("Hardware info and connection change both fired"), Records.Num(), 2);
	if (Records.Num() == 2)
	{
		TestTrue(TEXT("Hardware info came first"), Records[0].Kind == FScopedHardwareInfoListener::ERecordKind::HardwareInfoAvailable);
		TestTrue(TEXT("Hardware info carries the Connected state"), Records[0].ConnectionState == EInputDeviceConnectionState::Connected);
		TestTrue(TEXT("Hardware info carries the owning user"), Records[0].PlatformUser == User);
		TestTrue(TEXT("The connection change came second"), Records[1].Kind == FScopedHardwareInfoListener::ERecordKind::ConnectionChange);
	}
	return true;
}

// Without a descriptor the mapper announces the connection but not hardware info.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryInteropHardwareInfoSilentTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Mapper.HardwareInfoSilentWithoutDescriptor",
	RegistryInteropTestFlags)

bool FInputDeviceRegistryInteropHardwareInfoSilentTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryInteropCleanup Cleanup;
	const FInputDeviceId Device = RegistryInteropDevice(11);
	Cleanup.Track(Device);

	FGenericPlatformInputDeviceMapper Mapper(true, false);
	FScopedHardwareInfoListener Listener(Mapper, Device);

	Mapper.Internal_MapInputDeviceToUser(Device, RegistryInteropUser(1), EInputDeviceConnectionState::Connected);
	FlushRegistryInteropGameThreadTasks();

	TestEqual(TEXT("No hardware info without a descriptor"), Listener.NumRecordsOfKind(FScopedHardwareInfoListener::ERecordKind::HardwareInfoAvailable), 0);
	TestEqual(TEXT("The connection change still fired"), Listener.NumRecordsOfKind(FScopedHardwareInfoListener::ERecordKind::ConnectionChange), 1);
	return true;
}

// A descriptor registered AFTER the connection never produces a hardware-info broadcast; only the
// registry's own descriptor-changed delegate reports it. This is why consumers must listen to both.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryInteropLateRegistrationTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Mapper.LateRegistrationDoesNotFireHardwareInfo",
	RegistryInteropTestFlags)

bool FInputDeviceRegistryInteropLateRegistrationTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryInteropCleanup Cleanup;
	const FInputDeviceId Device = RegistryInteropDevice(12);
	Cleanup.Track(Device);

	FGenericPlatformInputDeviceMapper Mapper(true, false);
	FScopedHardwareInfoListener Listener(Mapper, Device);
	FScopedRegistryInteropListener DescriptorListener;

	Mapper.Internal_MapInputDeviceToUser(Device, RegistryInteropUser(2), EInputDeviceConnectionState::Connected);
	FInputDeviceRegistry::RegisterDevice(MakeRegistryInteropDescriptor(Device, "RegistryInteropIface", "RegistryInterop_Late"));
	FlushRegistryInteropGameThreadTasks();

	TestEqual(TEXT("No hardware info for a late registration"), Listener.NumRecordsOfKind(FScopedHardwareInfoListener::ERecordKind::HardwareInfoAvailable), 0);
	TestEqual(TEXT("The late registration was reported by the registry"), DescriptorListener.NumRecordsForDevice(Device), 1);
	return true;
}

#if !UE_BUILD_SHIPPING

// The mapper asks FindDescriptor, so a tooling simulation alone makes it announce hardware info.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryInteropSimulatedHardwareInfoTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Mapper.SimulatedDescriptorCountsAsHardwareInfo",
	RegistryInteropTestFlags)

bool FInputDeviceRegistryInteropSimulatedHardwareInfoTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryInteropCleanup Cleanup;
	const FInputDeviceId Device = RegistryInteropDevice(13);
	Cleanup.Track(Device);

	FGenericPlatformInputDeviceMapper Mapper(true, false);
	FScopedHardwareInfoListener Listener(Mapper, Device);

	FInputDeviceRegistry::SetSimulatedDescriptor(Device, MakeRegistryInteropDescriptor(Device, "RegistryInteropSim", "RegistryInterop_SimConnected"));
	Mapper.Internal_MapInputDeviceToUser(Device, RegistryInteropUser(3), EInputDeviceConnectionState::Connected);
	FlushRegistryInteropGameThreadTasks();

	TestEqual(TEXT("A simulated descriptor counts as hardware info"), Listener.NumRecordsOfKind(FScopedHardwareInfoListener::ERecordKind::HardwareInfoAvailable), 1);
	return true;
}

#endif // !UE_BUILD_SHIPPING

// The registry keeps descriptors across disconnects, so a disconnect still announces hardware info.
// Only an explicit RemoveDevice takes it away.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryInteropDisconnectTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Mapper.DisconnectKeepsDescriptor",
	RegistryInteropTestFlags)

bool FInputDeviceRegistryInteropDisconnectTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryInteropCleanup Cleanup;
	const FInputDeviceId Device = RegistryInteropDevice(14);
	const FPlatformUserId User  = RegistryInteropUser(4);
	Cleanup.Track(Device);

	FGenericPlatformInputDeviceMapper Mapper(true, false);
	FScopedHardwareInfoListener Listener(Mapper, Device);

	FInputDeviceRegistry::RegisterDevice(MakeRegistryInteropDescriptor(Device, "RegistryInteropIface", "RegistryInterop_Persistent"));
	Mapper.Internal_MapInputDeviceToUser(Device, User, EInputDeviceConnectionState::Connected);
	Mapper.Internal_MapInputDeviceToUser(Device, User, EInputDeviceConnectionState::Disconnected);
	FlushRegistryInteropGameThreadTasks();

	TestTrue(TEXT("The descriptor survives the disconnect"), FInputDeviceRegistry::FindDescriptor(Device).IsSet());

	TArray<FScopedHardwareInfoListener::FRecord> Records = Listener.GetRecords();
	TestEqual(TEXT("Connect and disconnect each announced hardware info and a connection change"), Records.Num(), 4);
	if (Records.Num() == 4)
	{
		TestTrue(TEXT("The disconnect announced hardware info"),
			Records[2].Kind == FScopedHardwareInfoListener::ERecordKind::HardwareInfoAvailable && Records[2].ConnectionState == EInputDeviceConnectionState::Disconnected);
	}

	FInputDeviceRegistry::RemoveDevice(Device);
	Mapper.Internal_MapInputDeviceToUser(Device, User, EInputDeviceConnectionState::Connected);
	FlushRegistryInteropGameThreadTasks();

	Records = Listener.GetRecords();
	TestEqual(TEXT("After RemoveDevice the reconnect announced only the connection change"), Records.Num(), 5);
	if (Records.Num() == 5)
	{
		TestTrue(TEXT("The last record is a connection change"), Records[4].Kind == FScopedHardwareInfoListener::ERecordKind::ConnectionChange);
	}
	return true;
}

// The mapper samples FindDescriptor on the thread that maps the device, BEFORE it hops to the game
// thread. A device mapped on a worker and registered right after is in the registry when the game
// thread broadcast runs, but hardware info is still not announced. Pins today's behavior: platforms
// must register a device before they map it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryInteropSampledAtMapTimeTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Mapper.HardwareInfoSampledAtMapTimeNotBroadcastTime",
	RegistryInteropTestFlags)

bool FInputDeviceRegistryInteropSampledAtMapTimeTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryInteropCleanup Cleanup;
	const FInputDeviceId Device = RegistryInteropDevice(15);
	Cleanup.Track(Device);

	FGenericPlatformInputDeviceMapper Mapper(true, false);
	FScopedHardwareInfoListener Listener(Mapper, Device);

	Async(EAsyncExecution::Thread, [&Mapper, Device]()
	{
		Mapper.Internal_MapInputDeviceToUser(Device, RegistryInteropUser(5), EInputDeviceConnectionState::Connected);
		FInputDeviceRegistry::RegisterDevice(MakeRegistryInteropDescriptor(Device, "RegistryInteropIface", "RegistryInterop_WorkerMapped"));
	}).Wait();

	TestTrue(TEXT("The descriptor is registered before the game-thread broadcast runs"), FInputDeviceRegistry::FindDescriptor(Device).IsSet());
	FlushRegistryInteropGameThreadTasks();

	TestEqual(TEXT("Hardware info was decided at map time, so it is not announced"), Listener.NumRecordsOfKind(FScopedHardwareInfoListener::ERecordKind::HardwareInfoAvailable), 0);
	TestEqual(TEXT("The connection change was announced on the game thread"), Listener.NumRecordsOfKind(FScopedHardwareInfoListener::ERecordKind::ConnectionChange), 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
