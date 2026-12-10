// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Tasks/Task.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "VisualLogger/VisualLogger.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS && UE_DEBUG_RECORDING_USING_VLOG

namespace UE::VisualLogger::Tests::DeviceList
{
	class FCountingDevice : public FVisualLogDevice
	{
	public:
		virtual void Serialize(const UObject* InLogOwner, const FName& InOwnerName, const FName& InOwnerDisplayName, const FName& InOwnerClassName, const FVisualLogEntry& InLogEntry) override
		{
			NumSerialized.fetch_add(1, std::memory_order_relaxed);
			if (!bListed)
			{
				NumSerializedWhileUnlisted.fetch_add(1, std::memory_order_relaxed);
			}
		}

		std::atomic<int32> NumSerialized = 0;
		std::atomic<int32> NumSerializedWhileUnlisted = 0;

		/** Set before AddDevice and cleared after RemoveDevice returns. */
		std::atomic<bool> bListed = false;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVisualLogDeviceListChangedDuringThreadFlushTest
	, "System.Engine.VisualLogger.Devices.Added and removed while another thread flushes"
	, EAutomationTestFlags::ClientContext | EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FVisualLogDeviceListChangedDuringThreadFlushTest::RunTest(const FString& Parameters)
{
	using namespace UE::VisualLogger::Tests::DeviceList;

	if (!FPlatformProcess::SupportsMultithreading())
	{
		AddInfo(TEXT("Skipped: needs a worker thread to flush on."));
		return true;
	}

	FVisualLogger& Logger = FVisualLogger::Get();
	const UObject* LogOwner = GetTransientPackage();

	// every listed device receives this test's entries
	if (FVisualLogger::IsRecording() || Logger.IsRecordingToTrace())
	{
		AddInfo(TEXT("Skipped: a visual log capture is active and would record this test's entries."));
		return true;
	}

	FCountingDevice StayingDevice;
	FCountingDevice ToggledDevice;
	StayingDevice.bListed = true;
	Logger.AddDevice(&StayingDevice);
	ON_SCOPE_EXIT
	{
		Logger.RemoveDevice(&ToggledDevice);
		Logger.RemoveDevice(&StayingDevice);
	};

	// the recorder's entry for the owner is created here, so the worker only reuses it and never resolves the owner's names or world
	// timestamps start from the clock so they stay above any entry an earlier run left for the owner
	const double BaseTimeStamp = FPlatformTime::Seconds();
	if (Logger.GetEntryToWrite(LogOwner, BaseTimeStamp) == nullptr)
	{
		AddInfo(TEXT("Skipped: the visual logger's allow lists reject the transient package."));
		return true;
	}
	Logger.Flush();
	StayingDevice.NumSerialized = 0;

	// each call with a later timestamp flushes the worker's previous entry through the device list from the worker thread
	// the first two calls only create the worker's entry and the recorder's, so every later one serializes once into each listed device
	constexpr int32 NumFlushes = 2000;
	std::atomic<bool> bTogglingStarted = false;
	std::atomic<bool> bWorkerDone = false;
	UE::Tasks::FTask Worker = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&Logger, LogOwner, BaseTimeStamp, &bTogglingStarted, &bWorkerDone]()
	{
		// toggling then runs from before the first flush until after the last
		while (!bTogglingStarted)
		{
			FPlatformProcess::Yield();
		}
		for (int32 Index = 1; Index <= NumFlushes; ++Index)
		{
			Logger.GetEntryToWrite(LogOwner, BaseTimeStamp + Index * 0.001);
		}
		bWorkerDone = true;
	});

	int32 NumToggles = 0;
	do
	{
		ToggledDevice.bListed = true;
		Logger.AddDevice(&ToggledDevice);
		Logger.RemoveDevice(&ToggledDevice);
		ToggledDevice.bListed = false;
		++NumToggles;
		bTogglingStarted = true;
	} while (!bWorkerDone);
	Worker.Wait();

	// deliver the worker's last entry while both devices are still alive
	Logger.Flush();

	AddInfo(FString::Printf(TEXT("%d device add/remove pairs ran during %d worker flushes; the toggled device took %d entries."), NumToggles, NumFlushes, ToggledDevice.NumSerialized.load()));
	TestTrue(TEXT("every worker flush reached the device that stayed listed"), StayingDevice.NumSerialized.load() >= NumFlushes - 2);
	TestTrue(TEXT("the device that stayed listed is still listed"), Logger.GetDevices().Contains(&StayingDevice));
	TestFalse(TEXT("the toggled device ended removed"), Logger.GetDevices().Contains(&ToggledDevice));
	TestEqual(TEXT("no flush serialized into the toggled device after RemoveDevice returned"), ToggledDevice.NumSerializedWhileUnlisted.load(), 0);

	return true;
}

namespace UE::VisualLogger::Tests::TickFlush
{
	/** Counts the entries serialized for two owners and logs the second owner while the first one's entry is being delivered. */
	class FFlushCountingDevice : public FVisualLogDevice
	{
	public:
		FFlushCountingDevice(const UObject* InOwner, const UObject* InLateOwner)
			: OwnerKey(InOwner)
			, LateOwnerKey(InLateOwner)
			, LateOwner(InLateOwner)
		{
			FVisualLogger::Get().AddDevice(this);
		}

		virtual ~FFlushCountingDevice() override
		{
			FVisualLogger::Get().RemoveDevice(this);
		}

		virtual void Serialize(const UObject* InLogOwner, const FName& InOwnerName, const FName& InOwnerDisplayName, const FName& InOwnerClassName, const FVisualLogEntry& InLogEntry) override
		{
			const FObjectKey LogOwnerKey(InLogOwner);
			if (LogOwnerKey == OwnerKey)
			{
				++NumOwnerEntries;
				if (bLogLateOwnerOnNextDelivery)
				{
					bLogLateOwnerOnNextDelivery = false;
					FVisualLogger::Get().GetEntryToWrite(LateOwner, FPlatformTime::Seconds());
				}
			}
			else if (LogOwnerKey == LateOwnerKey)
			{
				++NumLateOwnerEntries;
			}
		}

		/** Makes the next delivery of the owner's entry log the late owner, from inside Flush. */
		void LogLateOwnerOnNextDelivery()
		{
			bLogLateOwnerOnNextDelivery = true;
		}

		void ResetCounts()
		{
			NumOwnerEntries = 0;
			NumLateOwnerEntries = 0;
		}

		int32 GetNumOwnerEntries() const
		{
			return NumOwnerEntries;
		}

		int32 GetNumLateOwnerEntries() const
		{
			return NumLateOwnerEntries;
		}

	private:
		const FObjectKey OwnerKey;
		const FObjectKey LateOwnerKey;

		/** Kept alive by the test until its last step. */
		const UObject* const LateOwner;

		int32 NumOwnerEntries = 0;
		int32 NumLateOwnerEntries = 0;
		bool bLogLateOwnerOnNextDelivery = false;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVisualLogTickFlushTest
	, "System.Engine.VisualLogger.Devices.Tick delivers each entry once, including one logged during the flush"
	, EAutomationTestFlags::ClientContext | EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FVisualLogTickFlushTest::RunTest(const FString& Parameters)
{
	using namespace UE::VisualLogger::Tests::TickFlush;

	FVisualLogger& Logger = FVisualLogger::Get();
	if (FVisualLogger::IsRecording() || Logger.IsRecordingToTrace())
	{
		AddInfo(TEXT("Skipped: a visual log capture is active and would log between the test's frames."));
		return true;
	}

	// the late owner is new, so logging it from inside Flush creates a thread entry without taking EntryRWLock
	const UObject* LogOwner = GetTransientPackage();
	const TSharedRef<TStrongObjectPtr<UObject>> LateOwner = MakeShared<TStrongObjectPtr<UObject>>(CreatePackage(*(TEXT("/Temp/VLogTickFlushLateOwner_") + FGuid::NewGuid().ToString())));
	const TSharedRef<FFlushCountingDevice> Device = MakeShared<FFlushCountingDevice>(LogOwner, LateOwner->Get());

	// each step runs once FVisualLogger::Tick, driven by the core ticker, has run at least once since the previous step
	// two frames, because the previous step may have run after the core ticker in its own frame
	constexpr uint64 MinFramesBetweenSteps = 2;
	const TSharedRef<uint64> PreviousStepFrame = MakeShared<uint64>(GFrameCounter);
	const auto AfterTick = [PreviousStepFrame](TFunction<void()> Step)
	{
		return [PreviousStepFrame, Step = MoveTemp(Step)]()
		{
			if (GFrameCounter < *PreviousStepFrame + MinFramesBetweenSteps)
			{
				return false;
			}
			Step();
			*PreviousStepFrame = GFrameCounter;
			return true;
		};
	};

	const TSharedRef<bool> bSkipped = MakeShared<bool>(false);
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand(AfterTick([this, &Logger, LogOwner, Device, bSkipped]()
	{
		TestFalse(TEXT("no flush is pending once the ticker has run with nothing logged"), Logger.IsFlushRequired());
		Device->ResetCounts();
		// this also creates the game thread's entry map, which GetEntryToWrite must not create from inside Flush
		if (Logger.GetEntryToWrite(LogOwner, FPlatformTime::Seconds()) == nullptr)
		{
			AddInfo(TEXT("Skipped: the visual logger's allow lists reject the transient package."));
			*bSkipped = true;
			return;
		}
		TestTrue(TEXT("logging an entry requests a flush"), Logger.IsFlushRequired());
		Device->LogLateOwnerOnNextDelivery();
	})));

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand(AfterTick([this, Device, bSkipped]()
	{
		if (!*bSkipped)
		{
			TestEqual(TEXT("the ticker delivered the entry once"), Device->GetNumOwnerEntries(), 1);
		}
	})));

	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand(AfterTick([this, &Logger, Device, LateOwner, bSkipped]()
	{
		if (!*bSkipped)
		{
			TestEqual(TEXT("later ticks do not deliver the entry again"), Device->GetNumOwnerEntries(), 1);
			TestEqual(TEXT("a later tick delivered the entry logged while Flush ran"), Device->GetNumLateOwnerEntries(), 1);
			TestFalse(TEXT("the ticker consumed the flush request once nothing more was logged"), Logger.IsFlushRequired());
		}
	})));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && UE_DEBUG_RECORDING_USING_VLOG
