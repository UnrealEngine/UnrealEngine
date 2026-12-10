// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GenericPlatform/InputDeviceRegistry.h"

#include "Async/Async.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformProcess.h"
#include "Logging/LogCategory.h"
#include "Logging/LogSuppressionInterface.h"
#include "Logging/StructuredLog.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "Misc/FeedbackContext.h"
#include "Misc/Optional.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS

// Tests named KnownBug* pin a registry bug: they assert today's behavior, so they pass and the suite
// stays green. When the bug is fixed they fail on purpose; each comment says how to flip the assertion.

// Edge-case, delegate, simulated-descriptor and concurrency coverage for FInputDeviceRegistry on top
// of the basic suite in InputDeviceRegistryTest.cpp. The registry is a process-wide singleton, so every
// test uses device ids in a range of its own, filters delegate records to those ids, and removes
// everything it registered on the way out.

namespace UE::InputDeviceRegistryExtendedTest::Private
{
	// Clear of real devices, the mapper tests (900), the basic registry tests (1200), the interop
	// tests (1600), the mapper allocation tests (2000) and the mapper delegate tests (3000).
	constexpr int32 RegistryExtDeviceIdBase = 1500;

	// Program context only. In an editor or client, UInputDeviceSubsystem listens to the registry
	// delegate and stores the most recently used hardware device; broadcasts from other threads reach it
	// through a deferred game-thread task. Removing a test device does not undo that state, so the
	// synthetic devices would leak into the live subsystem after the test ends.
	constexpr EAutomationTestFlags RegistryExtTestFlags = EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;

	// For tests that call ClearAllSimulatedDescriptors, which drops every simulation in the process.
	constexpr EAutomationTestFlags RegistryExtProcessWideTestFlags = EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter;

	FInputDeviceId RegistryExtDevice(int32 Offset)
	{
		return FInputDeviceId::CreateFromInternalId(RegistryExtDeviceIdBase + Offset);
	}

	FInputDeviceDescriptor MakeRegistryExtDescriptor(const FInputDeviceId DeviceId, const FName InputDeviceName, const FName HardwareDeviceIdentifier)
	{
		FInputDeviceDescriptor Descriptor;
		Descriptor.HardwareDeviceHandle     = DeviceId;
		Descriptor.InputDeviceName          = InputDeviceName;
		Descriptor.HardwareDeviceIdentifier = HardwareDeviceIdentifier;
		return Descriptor;
	}

	/** Removes every tracked device's real and simulated descriptor on destruction. */
	struct FScopedRegistryExtCleanup
	{
		~FScopedRegistryExtCleanup()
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
	 * Routes Display/Warning/Error output straight to GLog for the scope, for tests that must make the
	 * registry log at Display (LogRegistryContents, Input.Devices.List). Those verbosities go through
	 * GWarn, which also prints them to the console; this keeps them out of the test run's stdout while
	 * GLog, and with it the automation framework's capture that the expected-message checks read,
	 * still receives every line.
	 */
	struct FScopedRegistryExtMuteConsole
	{
		FScopedRegistryExtMuteConsole()
			: SavedWarn(GWarn)
		{
			GWarn = &GLogOnly;
		}

		~FScopedRegistryExtMuteConsole()
		{
			GWarn = SavedWarn;
		}

		FScopedRegistryExtMuteConsole(const FScopedRegistryExtMuteConsole&) = delete;
		FScopedRegistryExtMuteConsole& operator=(const FScopedRegistryExtMuteConsole&) = delete;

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

	/**
	 * Clamps LogInputDeviceRegistry to Warning for the scope, so the stress tests do not write thousands
	 * of lines per run: the registry logs every call at Log, and LogRegistryContents logs at Display.
	 * Warnings and errors still get through. Declare it before the cleanup so the cleanup is quiet too.
	 */
	struct FScopedRegistryExtQuietLog
	{
#if !NO_LOGGING
		FScopedRegistryExtQuietLog()
			// The category is file-static in InputDeviceRegistry.cpp, so look it up by name.
			: Category(const_cast<FLogCategoryBase*>(FLogSuppressionInterface::Get().FindCategory(TEXT("LogInputDeviceRegistry"))))
		{
			if (Category)
			{
				SavedVerbosity = Category->GetVerbosity();
				Category->SetVerbosity(FMath::Min(SavedVerbosity, ELogVerbosity::Warning));
			}
		}

		~FScopedRegistryExtQuietLog()
		{
			if (Category)
			{
				Category->SetVerbosity(SavedVerbosity);
			}
		}

		FScopedRegistryExtQuietLog(const FScopedRegistryExtQuietLog&) = delete;
		FScopedRegistryExtQuietLog& operator=(const FScopedRegistryExtQuietLog&) = delete;

	private:
		FLogCategoryBase* Category = nullptr;
		ELogVerbosity::Type SavedVerbosity = ELogVerbosity::Log;
#endif // !NO_LOGGING
	};

	/**
	 * Saves one device's real and simulated descriptors and restores both on destruction. Used for ids
	 * a live process may own (device 0), where removing the descriptor outright would clobber real state.
	 * FindDescriptor returns the simulation when one is set, so the constructor reads it, clears the
	 * simulation (this does not broadcast), and reads again to get the real descriptor. A simulation
	 * identical to the real descriptor cannot be detected; it is not restored, which FindDescriptor
	 * cannot observe.
	 */
	struct FScopedRegistryExtDeviceSnapshot
	{
		explicit FScopedRegistryExtDeviceSnapshot(const FInputDeviceId InDeviceId)
			: DeviceId(InDeviceId)
		{
			const TOptional<FInputDeviceDescriptor> Visible = FInputDeviceRegistry::FindDescriptor(DeviceId);
			FInputDeviceRegistry::ClearSimulatedDescriptor(DeviceId);
			Real = FInputDeviceRegistry::FindDescriptor(DeviceId);
			if (Visible.IsSet() && Visible != Real)
			{
				Simulated = Visible;
			}
		}

		~FScopedRegistryExtDeviceSnapshot()
		{
			FInputDeviceRegistry::ClearSimulatedDescriptor(DeviceId);
			FInputDeviceRegistry::RemoveDevice(DeviceId);
			if (Real.IsSet())
			{
				FInputDeviceRegistry::RegisterDevice(Real.GetValue());
			}
			if (Simulated.IsSet())
			{
				FInputDeviceRegistry::SetSimulatedDescriptor(DeviceId, Simulated.GetValue());
			}
		}

		FScopedRegistryExtDeviceSnapshot(const FScopedRegistryExtDeviceSnapshot&) = delete;
		FScopedRegistryExtDeviceSnapshot& operator=(const FScopedRegistryExtDeviceSnapshot&) = delete;

	private:
		FInputDeviceId                    DeviceId;
		TOptional<FInputDeviceDescriptor> Real;
		TOptional<FInputDeviceDescriptor> Simulated;
	};

	/**
	 * Scoped, thread-safe subscriber to the descriptor-changed delegate. Records every broadcast;
	 * queries filter by device so unrelated engine registrations can't perturb assertions.
	 */
	class FScopedRegistryExtListener
	{
	public:
		FScopedRegistryExtListener()
		{
			Handle = FInputDeviceRegistry::OnInputDeviceDescriptorChanged().AddLambda(
				[this](const FInputDeviceDescriptor& NewDescriptor)
				{
					FScopeLock Lock(&RecordsLock);
					Records.Add(NewDescriptor);
				});
		}

		~FScopedRegistryExtListener()
		{
			FInputDeviceRegistry::OnInputDeviceDescriptorChanged().Remove(Handle);
		}

		TArray<FInputDeviceDescriptor> GetRecordsForDevice(const FInputDeviceId DeviceId) const
		{
			FScopeLock Lock(&RecordsLock);
			TArray<FInputDeviceDescriptor> Result;
			for (const FInputDeviceDescriptor& Record : Records)
			{
				if (Record.HardwareDeviceHandle == DeviceId)
				{
					Result.Add(Record);
				}
			}
			return Result;
		}

		int32 NumRecordsForDevice(const FInputDeviceId DeviceId) const
		{
			return GetRecordsForDevice(DeviceId).Num();
		}

		TOptional<FInputDeviceDescriptor> GetLastRecordForDevice(const FInputDeviceId DeviceId) const
		{
			FScopeLock Lock(&RecordsLock);
			for (int32 RecordIndex = Records.Num() - 1; RecordIndex >= 0; --RecordIndex)
			{
				if (Records[RecordIndex].HardwareDeviceHandle == DeviceId)
				{
					return Records[RecordIndex];
				}
			}
			return TOptional<FInputDeviceDescriptor>();
		}

	private:
		mutable FCriticalSection       RecordsLock;
		TArray<FInputDeviceDescriptor> Records;
		FDelegateHandle                Handle;
	};

	/** Raw-object subscriber, so RemoveAll(this) is exercised the way UObject subscribers unsubscribe. */
	struct FRegistryExtRawSubscriber
	{
		void HandleDescriptorChanged(const FInputDeviceDescriptor& NewDescriptor)
		{
			if (NewDescriptor.HardwareDeviceHandle == WatchedDevice)
			{
				++CallCount;
			}
		}

		FInputDeviceId WatchedDevice;
		int32          CallCount = 0;
	};

	/**
	 * Reusable spin barrier: ArriveAndWait returns once all participants of the current round have
	 * arrived. Lets the concurrency tests line threads up on every round without sleeps.
	 */
	class FRegistryExtSpinBarrier
	{
	public:
		explicit FRegistryExtSpinBarrier(int32 InParticipantCount)
			: ParticipantCount(InParticipantCount)
		{
		}

		void ArriveAndWait()
		{
			const int32 RoundGeneration = Generation.load(std::memory_order_acquire);
			if (ArrivedCount.fetch_add(1, std::memory_order_acq_rel) + 1 == ParticipantCount)
			{
				ArrivedCount.store(0, std::memory_order_relaxed);
				Generation.fetch_add(1, std::memory_order_release);
				return;
			}

			while (Generation.load(std::memory_order_acquire) == RoundGeneration)
			{
				FPlatformProcess::Yield();
			}
		}

	private:
		const int32        ParticipantCount;
		std::atomic<int32> ArrivedCount{ 0 };
		std::atomic<int32> Generation{ 0 };
	};
}

using namespace UE::InputDeviceRegistryExtendedTest::Private;

// FInputDeviceId::IsValid is "id >= 0", so every negative id must be rejected - not only
// INPUTDEVICEID_NONE. A refactor to "!= INPUTDEVICEID_NONE" would accept -2.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtRejectsNegativeIdsTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Register.RejectsAnyNegativeDeviceId",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtRejectsNegativeIdsTest::RunTest(const FString& /*Parameters*/)
{
	AddExpectedErrorPlain(TEXT("RegisterDevice failed: HardwareDeviceHandle is not valid"), EAutomationExpectedErrorFlags::Contains, 2);

	FScopedRegistryExtListener Listener;
	const FInputDeviceId MinusTwo = FInputDeviceId::CreateFromInternalId(-2);
	const FInputDeviceId MinInt   = FInputDeviceId::CreateFromInternalId(MIN_int32);

	TestFalse(TEXT("Id -2 is rejected"), FInputDeviceRegistry::RegisterDevice(MakeRegistryExtDescriptor(MinusTwo, "RegistryExtInterface", "RegistryExt_MinusTwo")));
	TestFalse(TEXT("Id MIN_int32 is rejected"), FInputDeviceRegistry::RegisterDevice(MakeRegistryExtDescriptor(MinInt, "RegistryExtInterface", "RegistryExt_MinInt")));

	TestFalse(TEXT("Nothing was stored for -2"), FInputDeviceRegistry::FindDescriptor(MinusTwo).IsSet());
	TestFalse(TEXT("Nothing was stored for MIN_int32"), FInputDeviceRegistry::FindDescriptor(MinInt).IsSet());
	TestEqual(TEXT("No notification for -2"), Listener.NumRecordsForDevice(MinusTwo), 0);
	TestEqual(TEXT("No notification for MIN_int32"), Listener.NumRecordsForDevice(MinInt), 0);
	return true;
}

// Only the id is validated: platforms that have no name for a device register NAME_None fields, and
// that descriptor must still be stored and broadcast.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtAcceptsNoneNamesTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Register.AcceptsNoneNameFields",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtAcceptsNoneNamesTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	FScopedRegistryExtListener Listener;
	const FInputDeviceId Device = RegistryExtDevice(1);
	Cleanup.Track(Device);

	const FInputDeviceDescriptor Descriptor = MakeRegistryExtDescriptor(Device, NAME_None, NAME_None);
	TestTrue(TEXT("A descriptor with NAME_None fields is accepted"), FInputDeviceRegistry::RegisterDevice(Descriptor));

	const TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(Device);
	TestTrue(TEXT("The NAME_None descriptor reads back"), Found.IsSet() && Found.GetValue() == Descriptor);
	TestEqual(TEXT("The NAME_None descriptor was broadcast"), Listener.NumRecordsForDevice(Device), 1);
	return true;
}

// Device id 0 is the lowest valid id. Another part of the process may own id 0, so the snapshot
// restores its real and simulated descriptors afterwards.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtDeviceIdZeroTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Register.DeviceIdZeroIsValid",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtDeviceIdZeroTest::RunTest(const FString& /*Parameters*/)
{
	const FInputDeviceId DeviceZero = FInputDeviceId::CreateFromInternalId(0);
	FScopedRegistryExtDeviceSnapshot Snapshot(DeviceZero);

	const FInputDeviceDescriptor Descriptor = MakeRegistryExtDescriptor(DeviceZero, "RegistryExtInterface", "RegistryExt_DeviceZero");
	TestTrue(TEXT("Id 0 is accepted"), FInputDeviceRegistry::RegisterDevice(Descriptor));

	const TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(DeviceZero);
	TestTrue(TEXT("Id 0 reads back"), Found.IsSet() && Found.GetValue() == Descriptor);
	return true;
}

// FName equality ignores case, so a case-only rename is not a descriptor change: no broadcast. Pins
// today's behavior; in case-preserving builds the stored casing changes without listeners being told.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtCaseOnlyChangeTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Register.CaseOnlyNameChangeIsNotAChange",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtCaseOnlyChangeTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	FScopedRegistryExtListener Listener;
	const FInputDeviceId Device = RegistryExtDevice(2);
	Cleanup.Track(Device);

	FInputDeviceRegistry::RegisterDevice(MakeRegistryExtDescriptor(Device, "RegistryExtInterface", "RegistryExt_CasePad"));
	TestTrue(TEXT("Case-only re-registration still succeeds"),
		FInputDeviceRegistry::RegisterDevice(MakeRegistryExtDescriptor(Device, "REGISTRYEXTINTERFACE", "REGISTRYEXT_CASEPAD")));

	TestEqual(TEXT("A case-only change does not notify"), Listener.NumRecordsForDevice(Device), 1);
	return true;
}

// The FName number suffix is part of the name, so "Pad_1" -> "Pad_2" is a real change.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtNumberSuffixChangeTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Register.NameNumberSuffixChangeIsAChange",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtNumberSuffixChangeTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	FScopedRegistryExtListener Listener;
	const FInputDeviceId Device = RegistryExtDevice(3);
	Cleanup.Track(Device);

	const FInputDeviceDescriptor First  = MakeRegistryExtDescriptor(Device, "RegistryExtInterface", FName("RegistryExt_SuffixPad", 1));
	const FInputDeviceDescriptor Second = MakeRegistryExtDescriptor(Device, "RegistryExtInterface", FName("RegistryExt_SuffixPad", 2));
	FInputDeviceRegistry::RegisterDevice(First);
	FInputDeviceRegistry::RegisterDevice(Second);

	const TArray<FInputDeviceDescriptor> Records = Listener.GetRecordsForDevice(Device);
	TestEqual(TEXT("Both registrations notified"), Records.Num(), 2);
	if (Records.Num() == 2)
	{
		TestTrue(TEXT("The second notification carries the new suffix"), Records[1] == Second);
	}
	return true;
}

// Register/find/remove across many ids at once, so map growth and removal never lose or leak entries.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtManyDevicesTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Register.ManyDevicesRoundTrip",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtManyDevicesTest::RunTest(const FString& /*Parameters*/)
{
	constexpr int32 FirstOffset = 36;
	constexpr int32 DeviceCount = 64;

	FScopedRegistryExtCleanup Cleanup;
	FScopedRegistryExtListener Listener;
	for (int32 Index = 0; Index < DeviceCount; ++Index)
	{
		const FInputDeviceId Device = RegistryExtDevice(FirstOffset + Index);
		Cleanup.Track(Device);
		FInputDeviceRegistry::RegisterDevice(MakeRegistryExtDescriptor(Device, "RegistryExtInterface", FName("RegistryExt_Many", Index + 1)));
	}

	for (int32 Index = 0; Index < DeviceCount; Index += 2)
	{
		FInputDeviceRegistry::RemoveDevice(RegistryExtDevice(FirstOffset + Index));
	}

	int32 WrongOddCount = 0;
	int32 LeakedEvenCount = 0;
	for (int32 Index = 0; Index < DeviceCount; ++Index)
	{
		const FInputDeviceId Device = RegistryExtDevice(FirstOffset + Index);
		const TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(Device);
		if (Index % 2 == 0)
		{
			LeakedEvenCount += Found.IsSet() ? 1 : 0;
		}
		else if (!Found.IsSet() || Found.GetValue() != MakeRegistryExtDescriptor(Device, "RegistryExtInterface", FName("RegistryExt_Many", Index + 1)))
		{
			++WrongOddCount;
		}
	}
	TestEqual(TEXT("Every removed device reads back empty"), LeakedEvenCount, 0);
	TestEqual(TEXT("Every kept device keeps its descriptor"), WrongOddCount, 0);

	const FInputDeviceId Readded = RegistryExtDevice(FirstOffset);
	const FInputDeviceDescriptor ReaddedDescriptor = MakeRegistryExtDescriptor(Readded, "RegistryExtInterface", "RegistryExt_Readded");
	FInputDeviceRegistry::RegisterDevice(ReaddedDescriptor);
	const TOptional<FInputDeviceDescriptor> LastRecord = Listener.GetLastRecordForDevice(Readded);
	TestTrue(TEXT("Re-registering a removed id with a new descriptor broadcasts the new one"), LastRecord.IsSet() && LastRecord.GetValue() == ReaddedDescriptor);
	TestEqual(TEXT("The removed-then-readded id notified twice in total"), Listener.NumRecordsForDevice(Readded), 2);
	return true;
}

// Removing one device must not touch another; removing twice and removing a negative id are no-ops.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtRemoveIsolatedTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Remove.IsolatedAndIdempotent",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtRemoveIsolatedTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	const FInputDeviceId Removed = RegistryExtDevice(4);
	const FInputDeviceId Kept    = RegistryExtDevice(5);
	Cleanup.Track(Removed);
	Cleanup.Track(Kept);

	const FInputDeviceDescriptor KeptDescriptor = MakeRegistryExtDescriptor(Kept, "RegistryExtInterface", "RegistryExt_Kept");
	FInputDeviceRegistry::RegisterDevice(MakeRegistryExtDescriptor(Removed, "RegistryExtInterface", "RegistryExt_Removed"));
	FInputDeviceRegistry::RegisterDevice(KeptDescriptor);

	FInputDeviceRegistry::RemoveDevice(Removed);
	FInputDeviceRegistry::RemoveDevice(Removed);
	FInputDeviceRegistry::RemoveDevice(FInputDeviceId::CreateFromInternalId(-3));

	TestFalse(TEXT("The removed device reads back empty"), FInputDeviceRegistry::FindDescriptor(Removed).IsSet());
	const TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(Kept);
	TestTrue(TEXT("The other device is untouched"), Found.IsSet() && Found.GetValue() == KeptDescriptor);
	return true;
}

// ToString is what LogRegistryContents and the console commands print; tools parse it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtToStringTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Descriptor.ToStringFormat",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtToStringTest::RunTest(const FString& /*Parameters*/)
{
	TestEqual(TEXT("Every field is printed"),
		MakeRegistryExtDescriptor(RegistryExtDevice(6), "RegistryExtFoo", "RegistryExtBar").ToString(),
		FString(TEXT("DeviceId=1506 InputDeviceName=RegistryExtFoo HardwareDeviceIdentifier=RegistryExtBar")));

	TestEqual(TEXT("A default descriptor prints the invalid id and None names"),
		FInputDeviceDescriptor().ToString(),
		FString(TEXT("DeviceId=-1 InputDeviceName=None HardwareDeviceIdentifier=None")));
	return true;
}

// operator== compares every field, and operator!= is its exact negation.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtEqualityTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Descriptor.EqualityIsFieldwise",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtEqualityTest::RunTest(const FString& /*Parameters*/)
{
	const FInputDeviceDescriptor Base = MakeRegistryExtDescriptor(RegistryExtDevice(7), "RegistryExtInterface", "RegistryExt_Equal");
	const FInputDeviceDescriptor Same = Base;
	const FInputDeviceDescriptor OtherId         = MakeRegistryExtDescriptor(RegistryExtDevice(8), "RegistryExtInterface", "RegistryExt_Equal");
	const FInputDeviceDescriptor OtherName       = MakeRegistryExtDescriptor(RegistryExtDevice(7), "RegistryExtOther", "RegistryExt_Equal");
	const FInputDeviceDescriptor OtherIdentifier = MakeRegistryExtDescriptor(RegistryExtDevice(7), "RegistryExtInterface", "RegistryExt_Other");

	TestTrue(TEXT("A copy is equal"), Base == Same && !(Base != Same));
	TestTrue(TEXT("A different id is not equal"), Base != OtherId && !(Base == OtherId));
	TestTrue(TEXT("A different interface name is not equal"), Base != OtherName && !(Base == OtherName));
	TestTrue(TEXT("A different hardware identifier is not equal"), Base != OtherIdentifier && !(Base == OtherIdentifier));
	TestTrue(TEXT("Equality is symmetric"), OtherName != Base && !(OtherName == Base));
	return true;
}

// Every subscriber gets exactly one notification per change.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtEveryListenerTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Delegate.EveryListenerNotifiedOnce",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtEveryListenerTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	const FInputDeviceId Device = RegistryExtDevice(8);
	Cleanup.Track(Device);

	FScopedRegistryExtListener ListenerA;
	FScopedRegistryExtListener ListenerB;
	FScopedRegistryExtListener ListenerC;
	FInputDeviceRegistry::RegisterDevice(MakeRegistryExtDescriptor(Device, "RegistryExtInterface", "RegistryExt_Fanout"));

	TestEqual(TEXT("Listener A notified once"), ListenerA.NumRecordsForDevice(Device), 1);
	TestEqual(TEXT("Listener B notified once"), ListenerB.NumRecordsForDevice(Device), 1);
	TestEqual(TEXT("Listener C notified once"), ListenerC.NumRecordsForDevice(Device), 1);
	return true;
}

// Unsubscribing by handle and by RemoveAll(Object) - the way UObject subscribers detach on
// Deinitialize - must both stop further notifications.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtRemovedListenersTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Delegate.RemovedListenersNotNotified",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtRemovedListenersTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	const FInputDeviceId Device = RegistryExtDevice(9);
	Cleanup.Track(Device);

	FRegistryExtRawSubscriber RawSubscriber;
	RawSubscriber.WatchedDevice = Device;
	FInputDeviceRegistry::OnInputDeviceDescriptorChanged().AddRaw(&RawSubscriber, &FRegistryExtRawSubscriber::HandleDescriptorChanged);

	int32 LambdaCallCount = 0;
	const FDelegateHandle LambdaHandle = FInputDeviceRegistry::OnInputDeviceDescriptorChanged().AddLambda(
		[&LambdaCallCount, Device](const FInputDeviceDescriptor& NewDescriptor)
		{
			if (NewDescriptor.HardwareDeviceHandle == Device)
			{
				++LambdaCallCount;
			}
		});

	FInputDeviceRegistry::RegisterDevice(MakeRegistryExtDescriptor(Device, "RegistryExtInterface", "RegistryExt_BeforeRemove"));
	TestEqual(TEXT("The raw subscriber was notified while subscribed"), RawSubscriber.CallCount, 1);
	TestEqual(TEXT("The lambda was notified while subscribed"), LambdaCallCount, 1);

	FInputDeviceRegistry::OnInputDeviceDescriptorChanged().RemoveAll(&RawSubscriber);
	FInputDeviceRegistry::OnInputDeviceDescriptorChanged().Remove(LambdaHandle);

	FScopedRegistryExtListener Witness;
	FInputDeviceRegistry::RegisterDevice(MakeRegistryExtDescriptor(Device, "RegistryExtInterface", "RegistryExt_AfterRemove"));
	TestEqual(TEXT("The change after unsubscribing was broadcast"), Witness.NumRecordsForDevice(Device), 1);
	TestEqual(TEXT("RemoveAll stopped the raw subscriber"), RawSubscriber.CallCount, 1);
	TestEqual(TEXT("Remove(Handle) stopped the lambda"), LambdaCallCount, 1);
	return true;
}

// A handler may unsubscribe itself and subscribe someone else while the broadcast is running. Must not
// deadlock, must not call the removed handler again, and the new handler must see later changes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtSelfRemovalTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Delegate.ListenerRemovesItselfDuringBroadcast",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtSelfRemovalTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	const FInputDeviceId Device = RegistryExtDevice(10);
	Cleanup.Track(Device);

	const FInputDeviceDescriptor First  = MakeRegistryExtDescriptor(Device, "RegistryExtInterface", "RegistryExt_SelfRemoveFirst");
	const FInputDeviceDescriptor Second = MakeRegistryExtDescriptor(Device, "RegistryExtInterface", "RegistryExt_SelfRemoveSecond");

	int32 SelfRemovingCallCount = 0;
	TArray<FInputDeviceDescriptor> LateRecords;
	FDelegateHandle SelfRemovingHandle;
	FDelegateHandle LateHandle;

	SelfRemovingHandle = FInputDeviceRegistry::OnInputDeviceDescriptorChanged().AddLambda(
		[&SelfRemovingCallCount, &SelfRemovingHandle, &LateHandle, &LateRecords, Device](const FInputDeviceDescriptor& NewDescriptor)
		{
			if (NewDescriptor.HardwareDeviceHandle != Device)
			{
				return;
			}

			// Removing itself destroys this closure while it runs, so resolve every capture into a
			// local first and touch only locals once the invocation list has been modified.
			int32& CallCount = SelfRemovingCallCount;
			FDelegateHandle& OwnHandle = SelfRemovingHandle;
			FDelegateHandle& AddedHandle = LateHandle;
			TArray<FInputDeviceDescriptor>& AddedRecords = LateRecords;
			const FInputDeviceId WatchedDevice = Device;

			++CallCount;
			AddedHandle = FInputDeviceRegistry::OnInputDeviceDescriptorChanged().AddLambda(
				[&AddedRecords, WatchedDevice](const FInputDeviceDescriptor& LateDescriptor)
				{
					if (LateDescriptor.HardwareDeviceHandle == WatchedDevice)
					{
						AddedRecords.Add(LateDescriptor);
					}
				});
			FInputDeviceRegistry::OnInputDeviceDescriptorChanged().Remove(OwnHandle);
		});

	FInputDeviceRegistry::RegisterDevice(First);
	FInputDeviceRegistry::RegisterDevice(Second);
	FInputDeviceRegistry::OnInputDeviceDescriptorChanged().Remove(SelfRemovingHandle);
	FInputDeviceRegistry::OnInputDeviceDescriptorChanged().Remove(LateHandle);

	TestEqual(TEXT("The self-removing handler ran exactly once"), SelfRemovingCallCount, 1);
	TestTrue(TEXT("The handler subscribed mid-broadcast saw the next change"), LateRecords.Contains(Second));
	return true;
}

// A handler may retire the device it is being told about. The payload stays intact, the device is
// gone afterwards, and re-registering it counts as a first registration again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtRemoveInsideHandlerTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Delegate.RemoveDeviceInsideHandler",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtRemoveInsideHandlerTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	const FInputDeviceId Device = RegistryExtDevice(11);
	Cleanup.Track(Device);

	const FInputDeviceDescriptor Descriptor = MakeRegistryExtDescriptor(Device, "RegistryExtInterface", "RegistryExt_RemovedInHandler");

	int32 HandlerCallCount = 0;
	bool bPayloadIntact = true;
	const FDelegateHandle Handle = FInputDeviceRegistry::OnInputDeviceDescriptorChanged().AddLambda(
		[&HandlerCallCount, &bPayloadIntact, Descriptor](const FInputDeviceDescriptor& NewDescriptor)
		{
			if (NewDescriptor.HardwareDeviceHandle != Descriptor.HardwareDeviceHandle)
			{
				return;
			}
			++HandlerCallCount;
			FInputDeviceRegistry::RemoveDevice(NewDescriptor.HardwareDeviceHandle);
			bPayloadIntact &= (NewDescriptor == Descriptor);
		});

	FInputDeviceRegistry::RegisterDevice(Descriptor);
	TestFalse(TEXT("The handler's removal took effect"), FInputDeviceRegistry::FindDescriptor(Device).IsSet());

	FInputDeviceRegistry::RegisterDevice(Descriptor);
	FInputDeviceRegistry::OnInputDeviceDescriptorChanged().Remove(Handle);

	TestEqual(TEXT("The identical re-registration after removal notified again"), HandlerCallCount, 2);
	TestTrue(TEXT("The payload survived the removal inside the handler"), bPayloadIntact);
	return true;
}

namespace UE::InputDeviceRegistryExtendedTest::Private
{
	/**
	 * One run of the nested same-device scenario: a "re-registering" handler registers Second for the
	 * device when it sees First, and a recording listener is subscribed before or after it. Returns the
	 * recording listener's last record for the device.
	 */
	TOptional<FInputDeviceDescriptor> RunRegistryExtNestedReRegister(const FInputDeviceDescriptor& First, const FInputDeviceDescriptor& Second, bool bSubscribeRecorderFirst)
	{
		TUniquePtr<FScopedRegistryExtListener> Recorder;
		if (bSubscribeRecorderFirst)
		{
			Recorder = MakeUnique<FScopedRegistryExtListener>();
		}

		bool bReRegistered = false;
		const FDelegateHandle ReRegisterHandle = FInputDeviceRegistry::OnInputDeviceDescriptorChanged().AddLambda(
			[&bReRegistered, First, Second](const FInputDeviceDescriptor& NewDescriptor)
			{
				if (!bReRegistered && NewDescriptor == First)
				{
					bReRegistered = true;
					FInputDeviceRegistry::RegisterDevice(Second);
				}
			});

		if (!bSubscribeRecorderFirst)
		{
			Recorder = MakeUnique<FScopedRegistryExtListener>();
		}

		FInputDeviceRegistry::RegisterDevice(First);
		FInputDeviceRegistry::OnInputDeviceDescriptorChanged().Remove(ReRegisterHandle);

		const TOptional<FInputDeviceDescriptor> LastRecord = Recorder->GetLastRecordForDevice(First.HardwareDeviceHandle);
		FInputDeviceRegistry::RemoveDevice(First.HardwareDeviceHandle);
		return LastRecord;
	}
}

// KNOWN BUG, pinned: this test asserts today's behavior and passes. The broadcast runs after the write
// lock is released, so when a handler re-registers the SAME device, the nested broadcast of the newer
// descriptor reaches some listeners before the outer broadcast of the older one. Those listeners end
// on a stale descriptor while the registry holds the newer one. Which listeners are affected depends
// on subscription order, so both orders run, and today exactly one of them ends stale. When the bug is
// fixed this test fails: change it to require that both orders end on Second.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtNestedReRegisterOrderTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Delegate.KnownBugNestedReRegisterLeavesOneListenerStale",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtNestedReRegisterOrderTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	const FInputDeviceId Device = RegistryExtDevice(12);
	Cleanup.Track(Device);

	const FInputDeviceDescriptor First  = MakeRegistryExtDescriptor(Device, "RegistryExtInterface", "RegistryExt_NestedFirst");
	const FInputDeviceDescriptor Second = MakeRegistryExtDescriptor(Device, "RegistryExtInterface", "RegistryExt_NestedSecond");

	const TOptional<FInputDeviceDescriptor> RecorderFirstLast = RunRegistryExtNestedReRegister(First, Second, /*bSubscribeRecorderFirst*/ true);
	const TOptional<FInputDeviceDescriptor> RecorderLastLast  = RunRegistryExtNestedReRegister(First, Second, /*bSubscribeRecorderFirst*/ false);

	const auto EndsOn = [](const TOptional<FInputDeviceDescriptor>& Last, const FInputDeviceDescriptor& Expected)
	{
		return Last.IsSet() && Last.GetValue() == Expected;
	};
	TestTrue(TEXT("Each order ends on one of the two descriptors"),
		(EndsOn(RecorderFirstLast, First) || EndsOn(RecorderFirstLast, Second)) && (EndsOn(RecorderLastLast, First) || EndsOn(RecorderLastLast, Second)));
	TestTrue(TEXT("Known bug: exactly one subscription order ends on the stale descriptor"),
		EndsOn(RecorderFirstLast, First) != EndsOn(RecorderLastLast, First));
	return true;
}

#if !UE_BUILD_SHIPPING

// The broadcast payload is the REAL descriptor, while FindDescriptor prefers a simulated one. A handler
// that re-queries the registry therefore sees different data than the payload. Pins the divergence:
// consumers using FindDescriptor (the mapper) and consumers using the payload (UInputDeviceSubsystem)
// disagree while a simulation is active.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtPayloadVsSimulatedTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Delegate.PayloadDiffersFromFindDescriptorWhileSimulated",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtPayloadVsSimulatedTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	const FInputDeviceId Device = RegistryExtDevice(13);
	Cleanup.Track(Device);

	const FInputDeviceDescriptor Real      = MakeRegistryExtDescriptor(Device, "RegistryExtInterface", "RegistryExt_PayloadReal");
	const FInputDeviceDescriptor Simulated = MakeRegistryExtDescriptor(Device, "RegistryExtSimulated", "RegistryExt_PayloadSim");
	const FInputDeviceDescriptor RealNext  = MakeRegistryExtDescriptor(Device, "RegistryExtInterface", "RegistryExt_PayloadRealNext");

	FInputDeviceRegistry::RegisterDevice(Real);
	FInputDeviceRegistry::SetSimulatedDescriptor(Device, Simulated);

	TOptional<FInputDeviceDescriptor> Payload;
	TOptional<FInputDeviceDescriptor> FoundInsideHandler;
	const FDelegateHandle Handle = FInputDeviceRegistry::OnInputDeviceDescriptorChanged().AddLambda(
		[&Payload, &FoundInsideHandler, Device](const FInputDeviceDescriptor& NewDescriptor)
		{
			if (NewDescriptor.HardwareDeviceHandle == Device)
			{
				Payload = NewDescriptor;
				FoundInsideHandler = FInputDeviceRegistry::FindDescriptor(Device);
			}
		});

	FInputDeviceRegistry::RegisterDevice(RealNext);
	FInputDeviceRegistry::OnInputDeviceDescriptorChanged().Remove(Handle);

	TestTrue(TEXT("The payload is the new real descriptor"), Payload.IsSet() && Payload.GetValue() == RealNext);
	TestTrue(TEXT("FindDescriptor inside the handler returns the simulation"), FoundInsideHandler.IsSet() && FoundInsideHandler.GetValue() == Simulated);
	return true;
}

// Change detection compares against the stored REAL descriptor, never the simulated one.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtChangeDetectionIgnoresSimulatedTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Delegate.ChangeDetectionIgnoresSimulated",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtChangeDetectionIgnoresSimulatedTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	FScopedRegistryExtListener Listener;
	const FInputDeviceId Device = RegistryExtDevice(14);
	Cleanup.Track(Device);

	const FInputDeviceDescriptor Real      = MakeRegistryExtDescriptor(Device, "RegistryExtInterface", "RegistryExt_DetectReal");
	const FInputDeviceDescriptor Simulated = MakeRegistryExtDescriptor(Device, "RegistryExtSimulated", "RegistryExt_DetectSim");

	FInputDeviceRegistry::RegisterDevice(Real);
	FInputDeviceRegistry::SetSimulatedDescriptor(Device, Simulated);
	FInputDeviceRegistry::RegisterDevice(Real);
	TestEqual(TEXT("Re-registering the unchanged real descriptor under a simulation does not notify"), Listener.NumRecordsForDevice(Device), 1);

	FInputDeviceRegistry::RegisterDevice(Simulated);
	TestEqual(TEXT("Registering the simulated value as real is a change of the real descriptor"), Listener.NumRecordsForDevice(Device), 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtSimulatedOverwriteTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Simulated.SetTwiceOverwrites",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtSimulatedOverwriteTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	const FInputDeviceId Device = RegistryExtDevice(15);
	Cleanup.Track(Device);

	const FInputDeviceDescriptor SecondSimulation = MakeRegistryExtDescriptor(Device, "RegistryExtSimulated", "RegistryExt_SimSecond");
	FInputDeviceRegistry::SetSimulatedDescriptor(Device, MakeRegistryExtDescriptor(Device, "RegistryExtSimulated", "RegistryExt_SimFirst"));
	FInputDeviceRegistry::SetSimulatedDescriptor(Device, SecondSimulation);

	const TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(Device);
	TestTrue(TEXT("The latest simulation wins"), Found.IsSet() && Found.GetValue() == SecondSimulation);
	return true;
}

// Clearing an id that has no simulation is a no-op and must not disturb another id's simulation.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtClearUnsetSimulatedTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Simulated.ClearUnsetIdIsNoopAndIsolated",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtClearUnsetSimulatedTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	const FInputDeviceId Unset     = RegistryExtDevice(16);
	const FInputDeviceId Simulated = RegistryExtDevice(17);
	Cleanup.Track(Unset);
	Cleanup.Track(Simulated);

	const FInputDeviceDescriptor Simulation = MakeRegistryExtDescriptor(Simulated, "RegistryExtSimulated", "RegistryExt_Isolated");
	FInputDeviceRegistry::SetSimulatedDescriptor(Simulated, Simulation);
	FInputDeviceRegistry::ClearSimulatedDescriptor(Unset);

	TestFalse(TEXT("The never-simulated id still reads back empty"), FInputDeviceRegistry::FindDescriptor(Unset).IsSet());
	const TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(Simulated);
	TestTrue(TEXT("The other id's simulation is untouched"), Found.IsSet() && Found.GetValue() == Simulation);
	return true;
}

// Simulation never touches the real registry, so none of Set/Clear/ClearAll may broadcast.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtSimulatedNoBroadcastTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Simulated.SetAndClearNeverBroadcast",
	RegistryExtProcessWideTestFlags)

bool FInputDeviceRegistryExtSimulatedNoBroadcastTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	FScopedRegistryExtListener Listener;
	const FInputDeviceId Device = RegistryExtDevice(18);
	Cleanup.Track(Device);

	const FInputDeviceDescriptor Simulation = MakeRegistryExtDescriptor(Device, "RegistryExtSimulated", "RegistryExt_Quiet");
	FInputDeviceRegistry::SetSimulatedDescriptor(Device, Simulation);
	FInputDeviceRegistry::ClearSimulatedDescriptor(Device);
	FInputDeviceRegistry::SetSimulatedDescriptor(Device, Simulation);
	FInputDeviceRegistry::ClearAllSimulatedDescriptors();

	TestEqual(TEXT("No simulation call notified"), Listener.NumRecordsForDevice(Device), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtClearAllKeepsRealTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Simulated.ClearAllKeepsRealDescriptors",
	RegistryExtProcessWideTestFlags)

bool FInputDeviceRegistryExtClearAllKeepsRealTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	const FInputDeviceId Shadowed   = RegistryExtDevice(19);
	const FInputDeviceId Standalone = RegistryExtDevice(20);
	Cleanup.Track(Shadowed);
	Cleanup.Track(Standalone);

	const FInputDeviceDescriptor Real = MakeRegistryExtDescriptor(Shadowed, "RegistryExtInterface", "RegistryExt_ClearAllReal");
	FInputDeviceRegistry::RegisterDevice(Real);
	FInputDeviceRegistry::SetSimulatedDescriptor(Shadowed, MakeRegistryExtDescriptor(Shadowed, "RegistryExtSimulated", "RegistryExt_ClearAllShadow"));
	FInputDeviceRegistry::SetSimulatedDescriptor(Standalone, MakeRegistryExtDescriptor(Standalone, "RegistryExtSimulated", "RegistryExt_ClearAllStandalone"));

	FInputDeviceRegistry::ClearAllSimulatedDescriptors();

	const TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(Shadowed);
	TestTrue(TEXT("The real descriptor survives ClearAll"), Found.IsSet() && Found.GetValue() == Real);
	TestFalse(TEXT("The standalone simulation is gone"), FInputDeviceRegistry::FindDescriptor(Standalone).IsSet());
	return true;
}

// KNOWN BUG, pinned: this test asserts today's behavior and passes. RegisterDevice rejects invalid ids,
// but SetSimulatedDescriptor accepts them, after which FindDescriptor(INPUTDEVICEID_NONE) returns data
// for a device that cannot exist. When the bug is fixed this test fails: change it to TestFalse.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtSimulatedInvalidIdTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Simulated.KnownBugAcceptsInvalidDeviceId",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtSimulatedInvalidIdTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	Cleanup.Track(INPUTDEVICEID_NONE);

	FInputDeviceRegistry::SetSimulatedDescriptor(INPUTDEVICEID_NONE, MakeRegistryExtDescriptor(INPUTDEVICEID_NONE, "RegistryExtSimulated", "RegistryExt_InvalidSim"));
	TestTrue(TEXT("Known bug: an invalid id resolves to the simulated descriptor"), FInputDeviceRegistry::FindDescriptor(INPUTDEVICEID_NONE).IsSet());
	return true;
}

// KNOWN BUG, pinned: this test asserts today's behavior and passes. SetSimulatedDescriptor does not
// check that the descriptor's HardwareDeviceHandle matches the id it is stored under, so
// FindDescriptor(A) can return a descriptor that claims to be device B. When the bug is fixed this
// test fails: change it to require that a found descriptor names the id it was found under.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtSimulatedHandleMismatchTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Simulated.KnownBugAcceptsMismatchedHandle",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtSimulatedHandleMismatchTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	const FInputDeviceId Key   = RegistryExtDevice(21);
	const FInputDeviceId Other = RegistryExtDevice(22);
	Cleanup.Track(Key);
	Cleanup.Track(Other);

	FInputDeviceRegistry::SetSimulatedDescriptor(Key, MakeRegistryExtDescriptor(Other, "RegistryExtSimulated", "RegistryExt_Mismatch"));

	const TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(Key);
	TestTrue(TEXT("Known bug: the descriptor found for Key names the other device"), Found.IsSet() && Found.GetValue().HardwareDeviceHandle == Other);
	return true;
}

// LogRegistryContents tags each entry by how it relates to the simulation map: real only, real shadowed
// by a simulation (both sides), and simulation with no real descriptor.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtLogContentsTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Log.ContentsTagsEachEntry",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtLogContentsTest::RunTest(const FString& /*Parameters*/)
{
	FScopedRegistryExtCleanup Cleanup;
	const FInputDeviceId Active     = RegistryExtDevice(23);
	const FInputDeviceId Shadowed   = RegistryExtDevice(24);
	const FInputDeviceId Standalone = RegistryExtDevice(25);
	Cleanup.Track(Active);
	Cleanup.Track(Shadowed);
	Cleanup.Track(Standalone);

	FInputDeviceRegistry::RegisterDevice(MakeRegistryExtDescriptor(Active, "RegistryExtInterface", "RegistryExt_LogActive"));
	FInputDeviceRegistry::RegisterDevice(MakeRegistryExtDescriptor(Shadowed, "RegistryExtInterface", "RegistryExt_LogShadowedReal"));
	FInputDeviceRegistry::SetSimulatedDescriptor(Shadowed, MakeRegistryExtDescriptor(Shadowed, "RegistryExtSimulated", "RegistryExt_LogShadowedSim"));
	FInputDeviceRegistry::SetSimulatedDescriptor(Standalone, MakeRegistryExtDescriptor(Standalone, "RegistryExtSimulated", "RegistryExt_LogStandalone"));

	AddExpectedMessagePlain(TEXT("[ACTIVE    ] DeviceId=1523 "), EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("[OVERRIDDEN] DeviceId=1524 "), EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("[SHADOWS  ] DeviceId=1524 "), EAutomationExpectedMessageFlags::Contains, 1);
	AddExpectedMessagePlain(TEXT("[STANDALONE] DeviceId=1525 "), EAutomationExpectedMessageFlags::Contains, 1);

	{
		FScopedRegistryExtMuteConsole MuteConsole;
		FInputDeviceRegistry::LogRegistryContents();
	}
	return true;
}

#endif // !UE_BUILD_SHIPPING

// Regression guard for the thread-safe delegate: listeners are added and removed on two threads while
// two writers broadcast. Every writer call alternates between two descriptors, so every call is a
// change, and a permanent listener must see exactly one notification per call.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtSubscribeDuringBroadcastTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Concurrency.SubscribeUnsubscribeDuringBroadcast",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtSubscribeDuringBroadcastTest::RunTest(const FString& /*Parameters*/)
{
	constexpr int32 IterationCount = 500;

	FScopedRegistryExtQuietLog QuietLog;
	FScopedRegistryExtCleanup Cleanup;
	FScopedRegistryExtListener PermanentListener;
	const FInputDeviceId DeviceA = RegistryExtDevice(27);
	const FInputDeviceId DeviceB = RegistryExtDevice(28);
	Cleanup.Track(DeviceA);
	Cleanup.Track(DeviceB);

	// Writers, churners and the main thread start together so the churn overlaps the broadcasts.
	FRegistryExtSpinBarrier StartBarrier(5);
	std::atomic<bool> bWritersDone{ false };

	auto WriterBody = [&StartBarrier](const FInputDeviceId Device)
	{
		const FInputDeviceDescriptor Even = MakeRegistryExtDescriptor(Device, "RegistryExtInterface", "RegistryExt_ChurnEven");
		const FInputDeviceDescriptor Odd  = MakeRegistryExtDescriptor(Device, "RegistryExtInterface", "RegistryExt_ChurnOdd");
		StartBarrier.ArriveAndWait();
		for (int32 Iteration = 0; Iteration < IterationCount; ++Iteration)
		{
			FInputDeviceRegistry::RegisterDevice(Iteration % 2 == 0 ? Even : Odd);
		}
	};

	// Whether a churned listener catches a broadcast is timing-dependent, so it records nothing; the
	// assertions are on the permanent listener only.
	auto ChurnBody = [&StartBarrier, &bWritersDone]()
	{
		StartBarrier.ArriveAndWait();
		while (!bWritersDone.load(std::memory_order_acquire))
		{
			const FDelegateHandle Handle = FInputDeviceRegistry::OnInputDeviceDescriptorChanged().AddLambda(
				[](const FInputDeviceDescriptor& /*NewDescriptor*/)
				{
				});
			FInputDeviceRegistry::OnInputDeviceDescriptorChanged().Remove(Handle);
		}
	};

	TFuture<void> WriterA = Async(EAsyncExecution::Thread, [&WriterBody, DeviceA]() { WriterBody(DeviceA); });
	TFuture<void> WriterB = Async(EAsyncExecution::Thread, [&WriterBody, DeviceB]() { WriterBody(DeviceB); });
	TFuture<void> ChurnA  = Async(EAsyncExecution::Thread, [&ChurnBody]() { ChurnBody(); });
	TFuture<void> ChurnB  = Async(EAsyncExecution::Thread, [&ChurnBody]() { ChurnBody(); });

	StartBarrier.ArriveAndWait();
	WriterA.Wait();
	WriterB.Wait();
	bWritersDone.store(true, std::memory_order_release);
	ChurnA.Wait();
	ChurnB.Wait();

	TestEqual(TEXT("Writer A: one notification per registration"), PermanentListener.NumRecordsForDevice(DeviceA), IterationCount);
	TestEqual(TEXT("Writer B: one notification per registration"), PermanentListener.NumRecordsForDevice(DeviceB), IterationCount);
	return true;
}

// Change detection runs under the write lock: when two threads register the IDENTICAL new descriptor
// at the same moment, exactly one of them reports a change. Each round uses a fresh descriptor so the
// first registration of every round is a change and the second is not.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtIdenticalRegisterTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Concurrency.IdenticalRegisterExactlyOneBroadcast",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtIdenticalRegisterTest::RunTest(const FString& /*Parameters*/)
{
	constexpr int32 RoundCount = 200;

	FScopedRegistryExtQuietLog QuietLog;
	FScopedRegistryExtCleanup Cleanup;
	FScopedRegistryExtListener Listener;
	const FInputDeviceId Device = RegistryExtDevice(29);
	Cleanup.Track(Device);

	FRegistryExtSpinBarrier RoundBarrier(2);
	auto RacerBody = [&RoundBarrier, Device]()
	{
		for (int32 Round = 0; Round < RoundCount; ++Round)
		{
			RoundBarrier.ArriveAndWait();
			FInputDeviceRegistry::RegisterDevice(MakeRegistryExtDescriptor(Device, "RegistryExtInterface", FName("RegistryExt_Identical", Round + 1)));
		}
	};

	TFuture<void> RacerA = Async(EAsyncExecution::Thread, [&RacerBody]() { RacerBody(); });
	TFuture<void> RacerB = Async(EAsyncExecution::Thread, [&RacerBody]() { RacerBody(); });
	RacerA.Wait();
	RacerB.Wait();

	TestEqual(TEXT("Exactly one notification per round"), Listener.NumRecordsForDevice(Device), RoundCount);
	return true;
}

// Register, remove and find on one id from several threads. Readers must only ever see one writer's
// complete descriptor or nothing - never a mix of fields.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtRegisterRemoveFindTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Concurrency.RegisterRemoveFindNoTornReads",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtRegisterRemoveFindTest::RunTest(const FString& /*Parameters*/)
{
	constexpr int32 IterationCount = 500;
	constexpr int32 MinReadCount   = 200;

	FScopedRegistryExtQuietLog QuietLog;
	FScopedRegistryExtCleanup Cleanup;
	const FInputDeviceId Device = RegistryExtDevice(30);
	Cleanup.Track(Device);

	const FInputDeviceDescriptor ByA = MakeRegistryExtDescriptor(Device, "RegistryExtWriterA", "RegistryExt_TornA");
	const FInputDeviceDescriptor ByB = MakeRegistryExtDescriptor(Device, "RegistryExtWriterB", "RegistryExt_TornB");

	// Writers and readers start together, and each writer keeps writing until the readers have done
	// MinReadCount reads, so the reads are guaranteed to overlap the writes.
	FRegistryExtSpinBarrier StartBarrier(4);
	std::atomic<bool> bWritersDone{ false };
	std::atomic<int32> ReadCount{ 0 };
	std::atomic<int32> TornReadCount{ 0 };

	auto KeepWriting = [&ReadCount](const int32 Iteration)
	{
		return Iteration < IterationCount || ReadCount.load(std::memory_order_relaxed) < MinReadCount;
	};

	TFuture<void> WriterA = Async(EAsyncExecution::Thread, [&StartBarrier, &KeepWriting, ByA, Device]()
	{
		StartBarrier.ArriveAndWait();
		for (int32 Iteration = 0; KeepWriting(Iteration); ++Iteration)
		{
			FInputDeviceRegistry::RegisterDevice(ByA);
			FInputDeviceRegistry::RemoveDevice(Device);
		}
	});
	TFuture<void> WriterB = Async(EAsyncExecution::Thread, [&StartBarrier, &KeepWriting, ByB]()
	{
		StartBarrier.ArriveAndWait();
		for (int32 Iteration = 0; KeepWriting(Iteration); ++Iteration)
		{
			FInputDeviceRegistry::RegisterDevice(ByB);
		}
	});

	auto ReaderBody = [&StartBarrier, &bWritersDone, &ReadCount, &TornReadCount, ByA, ByB, Device]()
	{
		StartBarrier.ArriveAndWait();
		while (!bWritersDone.load(std::memory_order_acquire))
		{
			const TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(Device);
			ReadCount.fetch_add(1, std::memory_order_relaxed);
			if (Found.IsSet() && Found.GetValue() != ByA && Found.GetValue() != ByB)
			{
				TornReadCount.fetch_add(1, std::memory_order_relaxed);
			}
		}
	};
	TFuture<void> ReaderA = Async(EAsyncExecution::Thread, ReaderBody);
	TFuture<void> ReaderB = Async(EAsyncExecution::Thread, ReaderBody);

	WriterA.Wait();
	WriterB.Wait();
	bWritersDone.store(true, std::memory_order_release);
	ReaderA.Wait();
	ReaderB.Wait();

	TestTrue(TEXT("The readers ran while the writers were writing"), ReadCount.load() >= MinReadCount);
	TestEqual(TEXT("No reader saw a torn descriptor"), TornReadCount.load(), 0);

	FInputDeviceRegistry::RegisterDevice(ByA);
	const TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(Device);
	TestTrue(TEXT("The registry is consistent after the contention"), Found.IsSet() && Found.GetValue() == ByA);
	return true;
}

#if !UE_BUILD_SHIPPING

// Simulated set/clear/ClearAll race FindDescriptor readers and LogRegistryContents. The real descriptor
// is always present, so every read must return the real or one of the simulated values, never nothing
// and never a mix.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtSimulatedConcurrencyTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Concurrency.SimulatedSetClearFindAndLog",
	RegistryExtProcessWideTestFlags)

bool FInputDeviceRegistryExtSimulatedConcurrencyTest::RunTest(const FString& /*Parameters*/)
{
	constexpr int32 IterationCount = 500;
	constexpr int32 MinReadCount   = 200;
	constexpr int32 LogCallCount   = 5;

	// LogRegistryContents still takes the read lock and walks both maps; only its output is dropped.
	FScopedRegistryExtQuietLog QuietLog;
	FScopedRegistryExtCleanup Cleanup;
	const FInputDeviceId Device = RegistryExtDevice(31);
	Cleanup.Track(Device);

	const FInputDeviceDescriptor Real       = MakeRegistryExtDescriptor(Device, "RegistryExtInterface", "RegistryExt_SimRaceReal");
	const FInputDeviceDescriptor SimulatedA = MakeRegistryExtDescriptor(Device, "RegistryExtSimulatedA", "RegistryExt_SimRaceA");
	const FInputDeviceDescriptor SimulatedB = MakeRegistryExtDescriptor(Device, "RegistryExtSimulatedB", "RegistryExt_SimRaceB");
	FInputDeviceRegistry::RegisterDevice(Real);

	// Writers, logger and reader start together, and each writer keeps writing until the reader has
	// done MinReadCount reads, so the reads are guaranteed to overlap the simulation churn.
	FRegistryExtSpinBarrier StartBarrier(4);
	std::atomic<bool> bWritersDone{ false };
	std::atomic<int32> ReadCount{ 0 };
	std::atomic<int32> BadReadCount{ 0 };

	auto KeepWriting = [&ReadCount](const int32 Iteration)
	{
		return Iteration < IterationCount || ReadCount.load(std::memory_order_relaxed) < MinReadCount;
	};

	TFuture<void> WriterA = Async(EAsyncExecution::Thread, [&StartBarrier, &KeepWriting, SimulatedA, Device]()
	{
		StartBarrier.ArriveAndWait();
		for (int32 Iteration = 0; KeepWriting(Iteration); ++Iteration)
		{
			FInputDeviceRegistry::SetSimulatedDescriptor(Device, SimulatedA);
			FInputDeviceRegistry::ClearSimulatedDescriptor(Device);
		}
	});
	TFuture<void> WriterB = Async(EAsyncExecution::Thread, [&StartBarrier, &KeepWriting, SimulatedB, Device]()
	{
		StartBarrier.ArriveAndWait();
		for (int32 Iteration = 0; KeepWriting(Iteration); ++Iteration)
		{
			FInputDeviceRegistry::SetSimulatedDescriptor(Device, SimulatedB);
			FInputDeviceRegistry::ClearAllSimulatedDescriptors();
		}
	});
	TFuture<void> Logger = Async(EAsyncExecution::Thread, [&StartBarrier]()
	{
		StartBarrier.ArriveAndWait();
		for (int32 Iteration = 0; Iteration < LogCallCount; ++Iteration)
		{
			FInputDeviceRegistry::LogRegistryContents();
		}
	});

	auto ReaderBody = [&StartBarrier, &bWritersDone, &ReadCount, &BadReadCount, Real, SimulatedA, SimulatedB, Device]()
	{
		StartBarrier.ArriveAndWait();
		while (!bWritersDone.load(std::memory_order_acquire))
		{
			const TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(Device);
			ReadCount.fetch_add(1, std::memory_order_relaxed);
			if (!Found.IsSet() || (Found.GetValue() != Real && Found.GetValue() != SimulatedA && Found.GetValue() != SimulatedB))
			{
				BadReadCount.fetch_add(1, std::memory_order_relaxed);
			}
		}
	};
	TFuture<void> Reader = Async(EAsyncExecution::Thread, ReaderBody);

	WriterA.Wait();
	WriterB.Wait();
	Logger.Wait();
	bWritersDone.store(true, std::memory_order_release);
	Reader.Wait();

	TestTrue(TEXT("The reader ran while the writers were writing"), ReadCount.load() >= MinReadCount);
	TestEqual(TEXT("Every read returned the real or a complete simulated descriptor"), BadReadCount.load(), 0);

	FInputDeviceRegistry::ClearSimulatedDescriptor(Device);
	const TOptional<FInputDeviceDescriptor> Found = FInputDeviceRegistry::FindDescriptor(Device);
	TestTrue(TEXT("Clearing the simulation restores the real descriptor"), Found.IsSet() && Found.GetValue() == Real);
	return true;
}

#endif // !UE_BUILD_SHIPPING

// Two threads register different descriptors for one device each round. Each round's descriptors are
// new and differ from each other, so both registrations are changes: every round must broadcast twice
// and store one of that round's two descriptors.
//
// KNOWN BUG, not asserted: thread A can commit first while thread B broadcasts first, so a listener's
// last notification can be older than what the registry stores (the cross-thread form of
// Delegate.KnownBugNestedReRegisterLeavesOneListenerStale). It hits in only some rounds, so it cannot be
// pinned without making the test flaky.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputDeviceRegistryExtCrossThreadOrderTest,
	"System.Runtime.ApplicationCore.InputDeviceRegistry.Concurrency.CrossThreadRegisterBroadcastsEveryChange",
	RegistryExtTestFlags)

bool FInputDeviceRegistryExtCrossThreadOrderTest::RunTest(const FString& /*Parameters*/)
{
	constexpr int32 RoundCount = 2000;

	FScopedRegistryExtQuietLog QuietLog;
	FScopedRegistryExtCleanup Cleanup;
	FScopedRegistryExtListener Listener;
	const FInputDeviceId Device = RegistryExtDevice(32);
	Cleanup.Track(Device);

	FRegistryExtSpinBarrier RoundBarrier(3);
	auto RacerBody = [&RoundBarrier, Device](const FName InputDeviceName)
	{
		for (int32 Round = 0; Round < RoundCount; ++Round)
		{
			RoundBarrier.ArriveAndWait();
			FInputDeviceRegistry::RegisterDevice(MakeRegistryExtDescriptor(Device, InputDeviceName, FName("RegistryExt_CrossRound", Round + 1)));
			RoundBarrier.ArriveAndWait();
		}
	};

	TFuture<void> RacerA = Async(EAsyncExecution::Thread, [&RacerBody]() { RacerBody("RegistryExtRacerA"); });
	TFuture<void> RacerB = Async(EAsyncExecution::Thread, [&RacerBody]() { RacerBody("RegistryExtRacerB"); });

	int32 BadStoreRoundCount = 0;
	for (int32 Round = 0; Round < RoundCount; ++Round)
	{
		RoundBarrier.ArriveAndWait();
		RoundBarrier.ArriveAndWait();

		const FName RoundIdentifier("RegistryExt_CrossRound", Round + 1);
		const TOptional<FInputDeviceDescriptor> Stored = FInputDeviceRegistry::FindDescriptor(Device);
		if (!Stored.IsSet()
			|| (Stored.GetValue() != MakeRegistryExtDescriptor(Device, "RegistryExtRacerA", RoundIdentifier)
				&& Stored.GetValue() != MakeRegistryExtDescriptor(Device, "RegistryExtRacerB", RoundIdentifier)))
		{
			++BadStoreRoundCount;
		}
	}
	RacerA.Wait();
	RacerB.Wait();

	TestEqual(TEXT("Rounds that did not store one of their own descriptors"), BadStoreRoundCount, 0);
	TestEqual(TEXT("Two notifications per round"), Listener.NumRecordsForDevice(Device), 2 * RoundCount);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
