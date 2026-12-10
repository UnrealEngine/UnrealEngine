// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Async/Async.h"
#include "Async/Future.h"
#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigAccessData.h"
#include "Misc/ConfigAccessTracking.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Timespan.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#if WITH_DEV_AUTOMATION_TESTS && UE_WITH_CONFIG_TRACKING

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAutoRTFMConfigAccessTrackingTest, "AutoRTFM + UE::ConfigAccessTracking", EAutomationTestFlags::EngineFilter | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext)

bool FAutoRTFMConfigAccessTrackingTest::RunTest(const FString& Parameters)
{
	using namespace UE::ConfigAccessTracking;

	if (!AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
	{
		ExecutionInfo.AddEvent(FAutomationEvent(EAutomationEventType::Info, TEXT("SKIPPED 'FAutoRTFMConfigAccessTrackingTest' test. AutoRTFM disabled.")));
		return true;
	}

	static constexpr const TCHAR* SectionName = TEXT("AutoRTFMConfigAccessTracking");
	static constexpr const TCHAR* KeyName = TEXT("TrackedKey");

	class FTestConfigFile : public TSharedFromThis<FTestConfigFile>
	{
	public:
		int32 ReadCount = 0;
		FName LastValueName;

		FTestConfigFile()
		{
			ConfigFile.Name = FName(TEXT("AutoRTFMConfigAccessTracking.ini"));
			ConfigFile.SetString(SectionName, KeyName, TEXT("TrackedValue"));
		}

		// Reads the tracked value, which reports the access to every registered callback.
		AUTORTFM_ENABLE void Read()
		{
			FString Value;
			ConfigFile.GetString(SectionName, KeyName, Value);
		}

		// Returns FConfigValueReadCallbackFunc that filters reads to just this FTestConfigFile,
		// incrementing ReadCount for each read, and storing the name of the last read ValueName.
		// The callback has the AutoRTFM-open mode, so that these records persist even if the
		// transaction aborts.
		AUTORTFM_ENABLE FConfigValueReadCallbackFunc MakeReadCallback()
		{
			return [Self = AsShared()] AUTORTFM_OPEN (const FConfigAccessData& AccessData, const FConfigFile* ReadFile)
			{
				if (ReadFile == &Self->ConfigFile)
				{
					++Self->ReadCount;
					Self->LastValueName = AccessData.GetValueName();
				}
			};
		}

		// Returns FConfigValueReadCallbackFunc that aborts the transaction when this FTestConfigFile is read.
		// The callback is left in the default (closed) mode, so the abort unwinds out of OnConfigValueRead as
		// soon as the callback asks for it, part way through the callback list.
		AUTORTFM_ENABLE FConfigValueReadCallbackFunc MakeAbortingReadCallback()
		{
			return [Self = AsShared()](const FConfigAccessData& AccessData, const FConfigFile* ReadFile)
			{
				if (ReadFile == &Self->ConfigFile)
				{
					AutoRTFM::AbortTransaction();
				}
			};
		}

		// As MakeAbortingReadCallback, but with the AutoRTFM-open mode. An abort asked for from the open does
		// not unwind until execution crosses back into closed code, so the callback returns to
		// OnConfigValueRead first and the unwind happens on that transition instead.
		AUTORTFM_ENABLE FConfigValueReadCallbackFunc MakeOpenAbortingReadCallback()
		{
			return [Self = AsShared()] AUTORTFM_OPEN (const FConfigAccessData& AccessData, const FConfigFile* ReadFile)
			{
				if (ReadFile == &Self->ConfigFile)
				{
					AutoRTFM::AbortTransaction();
				}
			};
		}

	private:
		FConfigFile ConfigFile;
	};

	auto GetSubscriberCount = []() -> int32
	{
		return UE::ConfigAccessTracking::Private::ConfigValueReadCallbackQuantity.load(std::memory_order_acquire);
	};

	// A read lock that OnConfigValueRead failed to release does not block further reads, only the write lock
	// that registering and unregistering a callback takes. Probing that write lock from another thread turns
	// such a leak into a test failure instead of a hang on the thread running the test.
	auto CanTakeWriteLock = []() -> bool
	{
		// Removing a handle that was never registered still takes the write lock, then finds nothing to do.
		const TFuture<void> Probe = Async(EAsyncExecution::Thread,
			[] { RemoveConfigValueReadCallback(FConfigValueReadCallbackId{}); });
		return Probe.WaitFor(FTimespan::FromSeconds(10));
	};

	// Every section gets a fresh config file with empty read counters,
	// and is expected to leave the subscriber list exactly as it found it.
	auto Section = [&](const TCHAR* Name, auto&& Body)
	{
		const TSharedRef<FTestConfigFile> File = MakeShared<FTestConfigFile>();

		const int32 SubscribersBefore = GetSubscriberCount();
		const bool bPassed = Body(*File);
		const int32 SubscribersAfter = GetSubscriberCount();

		if (!bPassed)
		{
			AddError(FString::Printf(TEXT("In section '%s'."), Name), 1);
		}
		else if (SubscribersAfter != SubscribersBefore)
		{
			AddError(FString::Printf(TEXT("Section '%s' left %d callback(s) registered."),
				Name, SubscribersAfter - SubscribersBefore), 1);
		}
	};

	Section(TEXT("Transact(AddConfigValueReadCallback)"), [&](FTestConfigFile& File)
	{
		FConfigValueReadCallbackId Id;

		AutoRTFM::Testing::Commit([&]
		{
			Id = AddConfigValueReadCallback(File.MakeReadCallback());
		});

		UTEST_TRUE_EXPR(Id.IsValid());

		File.Read();
		UTEST_EQUAL_EXPR(File.ReadCount, 1);
		UTEST_EQUAL_EXPR(File.LastValueName, FName(KeyName));

		RemoveConfigValueReadCallback(Id);

		File.Read();
		UTEST_EQUAL_EXPR(File.ReadCount, 1);

		return true;
	});

	Section(TEXT("Transact(AddConfigValueReadCallback, Abort)"), [&](FTestConfigFile& File)
	{
		FConfigValueReadCallbackId Id;

		AutoRTFM::Testing::Abort([&]
		{
			Id = AddConfigValueReadCallback(File.MakeReadCallback());
			AutoRTFM::AbortTransaction();
		});

		UTEST_FALSE_EXPR(Id.IsValid());

		File.Read();
		UTEST_EQUAL_EXPR(File.ReadCount, 0);

		return true;
	});

	Section(TEXT("Transact(Transact(AddConfigValueReadCallback, Abort))"), [&](FTestConfigFile& File)
	{
		AutoRTFM::Testing::Commit([&]
		{
			AutoRTFM::Testing::Abort([&]
			{
				AddConfigValueReadCallback(File.MakeReadCallback());
				AutoRTFM::AbortTransaction();
			});

			File.Read();
		});

		UTEST_EQUAL_EXPR(File.ReadCount, 0);

		return true;
	});

	Section(TEXT("AddConfigValueReadCallback, Transact(RemoveConfigValueReadCallback)"), [&](FTestConfigFile& File)
	{
		const FConfigValueReadCallbackId Id = AddConfigValueReadCallback(File.MakeReadCallback());

		File.Read();
		UTEST_EQUAL_EXPR(File.ReadCount, 1);

		AutoRTFM::Testing::Commit([&]
		{
			RemoveConfigValueReadCallback(Id);
		});

		File.Read();
		UTEST_EQUAL_EXPR(File.ReadCount, 1);

		return true;
	});

	Section(TEXT("AddConfigValueReadCallback, Transact(RemoveConfigValueReadCallback, Abort)"), [&](FTestConfigFile& File)
	{
		const FConfigValueReadCallbackId Id = AddConfigValueReadCallback(File.MakeReadCallback());
		const int32 SubscribersWithCallback = GetSubscriberCount();

		AutoRTFM::Testing::Abort([&]
		{
			RemoveConfigValueReadCallback(Id);
			AutoRTFM::AbortTransaction();
		});

		UTEST_EQUAL_EXPR(GetSubscriberCount(), SubscribersWithCallback);

		File.Read();
		UTEST_EQUAL_EXPR(File.ReadCount, 1);

		// A subscriber unregisters with the handle it was given, so the handle has to keep referring to the
		// callback across the aborted removal.
		RemoveConfigValueReadCallback(Id);

		File.Read();
		UTEST_EQUAL_EXPR(File.ReadCount, 1);

		return true;
	});

	Section(TEXT("Transact(AddConfigValueReadCallback, RemoveConfigValueReadCallback)"), [&](FTestConfigFile& File)
	{
		AutoRTFM::Testing::Commit([&]
		{
			const FConfigValueReadCallbackId Id = AddConfigValueReadCallback(File.MakeReadCallback());
			File.Read();
			RemoveConfigValueReadCallback(Id);
			File.Read();
		});

		UTEST_EQUAL_EXPR(File.ReadCount, 1);

		File.Read();
		UTEST_EQUAL_EXPR(File.ReadCount, 1);

		return true;
	});

	Section(TEXT("Transact(AddConfigValueReadCallback, RemoveConfigValueReadCallback, Abort)"), [&](FTestConfigFile& File)
	{
		const int32 SubscribersBefore = GetSubscriberCount();

		AutoRTFM::Testing::Abort([&]
		{
			const FConfigValueReadCallbackId Id = AddConfigValueReadCallback(File.MakeReadCallback());
			File.Read();
			RemoveConfigValueReadCallback(Id);
			AutoRTFM::AbortTransaction();
		});

		// Undoing the removal and then undoing the registration has to cancel out and leave nothing behind.
		UTEST_EQUAL_EXPR(GetSubscriberCount(), SubscribersBefore);

		// ReadCount is incremented in the open, so we should see an increment even if the transaction is aborted.
		UTEST_EQUAL_EXPR(File.ReadCount, 1);  

		// Nothing is registered any more, so this read goes unreported.
		File.Read();
		UTEST_EQUAL_EXPR(File.ReadCount, 1);

		return true;
	});

	Section(TEXT("Transact(FIgnoreScope(Read)), Transact(FIgnoreScope(Read), Abort)"), [&](FTestConfigFile& File)
	{
		const FConfigValueReadCallbackId Id = AddConfigValueReadCallback(File.MakeReadCallback());

		AutoRTFM::Testing::Commit([&]
		{
			FIgnoreScope IgnoreScope;
			File.Read();
		});

		UTEST_EQUAL_EXPR(File.ReadCount, 0);

		File.Read();
		UTEST_EQUAL_EXPR(File.ReadCount, 1);

		AutoRTFM::Testing::Abort([&]
		{
			FIgnoreScope IgnoreScope;
			File.Read();
			AutoRTFM::AbortTransaction();
		});

		UTEST_EQUAL_EXPR(File.ReadCount, 1);

		File.Read();
		UTEST_EQUAL_EXPR(File.ReadCount, 2);

		RemoveConfigValueReadCallback(Id);

		return true;
	});

	// A callback that aborts leaves OnConfigValueRead through an unwind rather than through the end of its
	// scope, so the read lock it holds over the callback list has to be released by an abort handler. These
	// sections probe that lock from another thread, which needs real threads to be available.
	if (FPlatformProcess::SupportsMultithreading())
	{
		Section(TEXT("AddConfigValueReadCallback(AbortTransaction), Transact(Read)"), [&](FTestConfigFile& File)
		{
			const FConfigValueReadCallbackId Id = AddConfigValueReadCallback(File.MakeAbortingReadCallback());

			AutoRTFM::Testing::Abort([&]
			{
				File.Read();
			});

			UTEST_TRUE_EXPR(CanTakeWriteLock());

			RemoveConfigValueReadCallback(Id);

			// The subscriber list survived the unwind, so reads are still reported after it.
			const FConfigValueReadCallbackId RecordId = AddConfigValueReadCallback(File.MakeReadCallback());
			File.Read();
			UTEST_EQUAL_EXPR(File.ReadCount, 1);
			RemoveConfigValueReadCallback(RecordId);

			return true;
		});

		Section(TEXT("AddConfigValueReadCallback(Open(AbortTransaction)), Transact(Read)"), [&](FTestConfigFile& File)
		{
			const FConfigValueReadCallbackId Id = AddConfigValueReadCallback(File.MakeOpenAbortingReadCallback());

			AutoRTFM::Testing::Abort([&]
			{
				File.Read();
			});

			UTEST_TRUE_EXPR(CanTakeWriteLock());

			RemoveConfigValueReadCallback(Id);

			const FConfigValueReadCallbackId RecordId = AddConfigValueReadCallback(File.MakeReadCallback());
			File.Read();
			UTEST_EQUAL_EXPR(File.ReadCount, 1);
			RemoveConfigValueReadCallback(RecordId);

			return true;
		});
	}
	else
	{
		ExecutionInfo.AddEvent(FAutomationEvent(EAutomationEventType::Info, TEXT("SKIPPED the abort-inside-callback sections of 'FAutoRTFMConfigAccessTrackingTest'. Multithreading disabled.")));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && UE_WITH_CONFIG_TRACKING
