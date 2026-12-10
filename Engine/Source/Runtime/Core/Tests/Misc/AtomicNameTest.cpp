// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/NameTypes.h"

#if WITH_TESTS

#include "HAL/PlatformProcess.h"
#include "HAL/Thread.h"
#include "Tests/TestHarnessAdapter.h"

#include <type_traits>

static_assert(std::is_trivially_copyable_v<FName>);
static_assert(sizeof(std::atomic<FName>) == sizeof(uint64));
static_assert(std::atomic<FName>::is_always_lock_free);
static_assert(std::is_standard_layout_v<std::atomic<FName>>);
static_assert(std::is_trivially_destructible_v<std::atomic<FName>>);
static_assert(std::is_same_v<std::atomic<FName>::value_type, FName>);
static_assert(!std::is_copy_constructible_v<std::atomic<FName>>);
static_assert(!std::is_copy_assignable_v<std::atomic<FName>>);

TEST_CASE_NAMED(FAtomicNameRoundTripTest, "System::Core::Misc::AtomicName::RoundTrip", "[ApplicationContextMask][EngineFilter]")
{
	// Also checks that default construction is suitable for the global preview-platform cache.
	static constinit std::atomic<FName> DefaultName;
	CHECK(DefaultName.load(std::memory_order_acquire).IsNone());

	const FName Names[] = {
		FName(),
		FName(TEXT("AtomicNameRoundTrip")),
		FName(TEXT("aTOMICnAMErOUNDtRIP")),
		FName(TEXT("AtomicNameRoundTrip_0")),
		FName(TEXT("aTOMICnAMErOUNDtRIP_12345")),
		FName(TEXT("AtomicNameRoundTrip_2147483646")),
		FName(TEXT("AtomicNameRoundTrip_001")),
		FName(TEXT("None_0")),
	};

	std::atomic<FName> Published;
	for (FName Name : Names)
	{
		std::atomic<FName> Initialized(Name);
		const FName InitialValue = Initialized.load(std::memory_order_acquire);
		CHECK(InitialValue == Name);
		CHECK(InitialValue.IsEqual(Name, ENameCase::CaseSensitive));
		Published.store(Name, std::memory_order_release);
		const FName Loaded = Published.load(std::memory_order_acquire);
		CHECK(Loaded == Name);
		CHECK(Loaded.IsEqual(Name, ENameCase::CaseSensitive));
		CHECK(Loaded.GetNumber() == Name.GetNumber());
		CHECK(Loaded.ToString() == Name.ToString());
	}
	Published.store(NAME_None, std::memory_order_release);
	CHECK(Published.load(std::memory_order_acquire).IsNone());
}

TEST_CASE_NAMED(FAtomicNameConcurrentPublicationTest, "System::Core::Misc::AtomicName::ConcurrentPublication", "[ApplicationContextMask][EngineFilter]")
{
	if (!FPlatformProcess::SupportsMultithreading())
	{
		return;
	}

	const FName Names[] = {
		FName(),
		FName(TEXT("AtomicNameConcurrentAlpha_17")),
		FName(TEXT("aTOMICnAMEcONCURRENTaLPHA_29")),
		FName(TEXT("AtomicNameConcurrentBeta_301")),
		FName(TEXT("None_0")),
	};
	constexpr int32 NumIterations = 50000;
	std::atomic<FName> Published;
	std::atomic<int32> Ready{0};
	std::atomic<bool> Start{false};
	std::atomic<bool> InvalidSnapshot{false};

	auto WaitForStart = [&]
	{
		Ready.fetch_add(1, std::memory_order_release);
		while (!Start.load(std::memory_order_acquire))
		{
			FPlatformProcess::SleepNoStats(0.0f);
		}
	};
	auto Write = [&](int32 Offset)
	{
		WaitForStart();
		for (int32 Index = 0; Index < NumIterations; ++Index)
		{
			Published.store(Names[(Index + Offset) % UE_ARRAY_COUNT(Names)], std::memory_order_release);
		}
	};
	auto Read = [&]
	{
		for (int32 Index = 0; Index < NumIterations; ++Index)
		{
			const FName Snapshot = Published.load(std::memory_order_acquire);
			bool bFound = false;
			for (FName Name : Names)
			{
				// Both identities must match the same published name.
				bFound |= (Snapshot == Name) && Snapshot.IsEqual(Name, ENameCase::CaseSensitive);
			}
			if (!bFound)
			{
				InvalidSnapshot.store(true, std::memory_order_relaxed);
			}
		}
	};

	FThread WriterA(TEXT("AtomicName.WriterA"), [&] { Write(0); });
	FThread WriterB(TEXT("AtomicName.WriterB"), [&] { Write(2); });
	FThread Reader(TEXT("AtomicName.Reader"), [&] { WaitForStart(); Read(); });
	while (Ready.load(std::memory_order_acquire) != 3)
	{
		FPlatformProcess::SleepNoStats(0.0f);
	}
	Start.store(true, std::memory_order_release);
	Read();
	WriterA.Join();
	WriterB.Join();
	Reader.Join();
	CHECK_FALSE(InvalidSnapshot.load(std::memory_order_relaxed));
}

TEST_CASE_NAMED(FAtomicNameStandardOperationsTest, "System::Core::Misc::AtomicName::StandardOperations", "[ApplicationContextMask][EngineFilter]")
{
	static constinit std::atomic<FName> InitializedNone{FName{}};
	CHECK(InitializedNone.load().IsNone());

	const FName First(TEXT("AtomicNameOperations_17"));
	const FName Cased(TEXT("aTOMICnAMEoPERATIONS_17"));
	const FName Second(TEXT("AtomicNameOperationsOther_29"));
	auto CheckName = [](FName Actual, FName Expected)
	{
		CHECK(Actual == Expected);
		CHECK(Actual.IsEqual(Expected, ENameCase::CaseSensitive));
		CHECK(Actual.GetNumber() == Expected.GetNumber());
	};

	// Exercise both the ordinary and volatile overload sets, including standard free functions.
	auto CheckOperations = [&](auto& Value)
	{
		CHECK(Value.is_lock_free());
		Value.store(First);
		CheckName(Value.load(), First);
		CheckName(Value.exchange(Second, std::memory_order_acq_rel), First);
		CheckName(Value.load(std::memory_order_relaxed), Second);
		CheckName(Value = First, First);
		CheckName(static_cast<FName>(Value), First);

		FName Expected = First;
		CHECK(Value.compare_exchange_strong(Expected, Second));
		CheckName(Expected, First); // Successful CAS must not modify Expected.
		CheckName(Value.load(), Second);
		CHECK_FALSE(Value.compare_exchange_strong(Expected, First));
		CheckName(Expected, Second); // Failed CAS reports the complete observed identity.
		CheckName(Value.load(), Second);

		CHECK(Value.compare_exchange_strong(Expected, First, std::memory_order_acq_rel, std::memory_order_acquire));
		CHECK_FALSE(Value.compare_exchange_strong(Expected, Second, std::memory_order_release, std::memory_order_relaxed));
		CheckName(Expected, First);
		CHECK(Value.compare_exchange_strong(Expected, Second, std::memory_order_release));
		CHECK_FALSE(Value.compare_exchange_strong(Expected, First, std::memory_order_acq_rel));
		CheckName(Expected, Second);

		// Weak CAS may fail spuriously. Do not assume one successful attempt.
		bool bExchanged = false;
		for (int32 Attempt = 0; Attempt != 1024 && !bExchanged; ++Attempt)
		{
			bExchanged = Value.compare_exchange_weak(Expected, First);
		}
		CHECK(bExchanged);
		CheckName(Expected, Second);
		CHECK_FALSE(Value.compare_exchange_weak(Expected, Second, std::memory_order_acq_rel));
		CheckName(Expected, First);
		bExchanged = false;
		for (int32 Attempt = 0; Attempt != 1024 && !bExchanged; ++Attempt)
		{
			bExchanged = Value.compare_exchange_weak(Expected, Second, std::memory_order_release, std::memory_order_relaxed);
		}
		CHECK(bExchanged);
		CheckName(Expected, First);
		CHECK_FALSE(Value.compare_exchange_weak(Expected, First, std::memory_order_acq_rel, std::memory_order_acquire));
		CheckName(Expected, Second);

#if WITH_CASE_PRESERVING_NAME
		Value.store(Cased);
		Expected = First;
		CHECK(Expected == Cased); // FName equality alone must not make this CAS succeed.
		CHECK_FALSE(Value.compare_exchange_strong(Expected, Second));
		CheckName(Expected, Cased);
		CheckName(Value.load(), Cased);
		CHECK(Value.compare_exchange_strong(Expected, Second));
		CheckName(Expected, Cased);
#endif

		// Microsoft's STL diagnoses volatile free functions using sizeof(FName), ignoring the
		// specialization being lock-free. Clang can emit this diagnostic from the template
		// definition despite call-site suppression. Test free functions on non-volatile values;
		// the volatile member functions are still exercised above and below.
		if constexpr (!std::is_volatile_v<std::remove_reference_t<decltype(Value)>>)
		{
			std::atomic_store_explicit(&Value, First, std::memory_order_release);
			CheckName(std::atomic_load_explicit(&Value, std::memory_order_acquire), First);
			CheckName(std::atomic_exchange(&Value, Second), First);
			Expected = First;
			CHECK_FALSE(std::atomic_compare_exchange_strong(&Value, &Expected, Cased));
			CheckName(Expected, Second);
			CHECK(std::atomic_compare_exchange_strong(&Value, &Expected, Cased));
			CheckName(std::atomic_load(&Value), Cased);
		}
		Value.store(NAME_None);
		Expected = Cased;
		CHECK_FALSE(Value.compare_exchange_strong(Expected, Second));
		CHECK(Expected.IsNone());
		CHECK(Value.compare_exchange_strong(Expected, First));
		CHECK(Expected.IsNone());
	};

	std::atomic<FName> Value;
	volatile std::atomic<FName> VolatileValue;
	CheckOperations(Value);
	CheckOperations(VolatileValue);
}

#if defined(__cpp_lib_atomic_wait) && __cpp_lib_atomic_wait >= 201907L
TEST_CASE_NAMED(FAtomicNameWaitNotifyTest, "System::Core::Misc::AtomicName::WaitNotify", "[ApplicationContextMask][EngineFilter]")
{
	if (!FPlatformProcess::SupportsMultithreading())
	{
		return;
	}

	const FName PublishedName(TEXT("AtomicNameWait_42"));
	for (bool bNotifyAll : {false, true})
	{
		std::atomic<FName> Value;
		std::atomic<int32> Ready{0};
		std::atomic<bool> InvalidSnapshot{false};
		int32 Payload = 0;
		auto Read = [&]
		{
			Ready.fetch_add(1, std::memory_order_release);
			Value.wait(FName{}, std::memory_order_acquire);
			const FName Snapshot = Value.load(std::memory_order_acquire);
			if (Payload != 42 || Snapshot != PublishedName || !Snapshot.IsEqual(PublishedName, ENameCase::CaseSensitive))
			{
				InvalidSnapshot.store(true, std::memory_order_relaxed);
			}
		};
		FThread ReaderA(TEXT("AtomicName.WaiterA"), Read);
		FThread ReaderB(TEXT("AtomicName.WaiterB"), [&] { if (bNotifyAll) { Read(); } });
		while (Ready.load(std::memory_order_acquire) != (bNotifyAll ? 2 : 1))
		{
			FPlatformProcess::SleepNoStats(0.0f);
		}
		Payload = 42;
		Value.store(PublishedName, std::memory_order_release);
		if (bNotifyAll)
		{
			std::atomic_notify_all(&Value);
		}
		else
		{
			std::atomic_notify_one(&Value);
		}
		ReaderA.Join();
		ReaderB.Join();
		CHECK_FALSE(InvalidSnapshot.load(std::memory_order_relaxed));
		// Waiting on an already different value returns without a notification.
		std::atomic_wait_explicit(&Value, FName{}, std::memory_order_relaxed);
	}
}
#endif // __cpp_lib_atomic_wait

#if WITH_CASE_PRESERVING_NAME && !UE_FNAME_OUTLINE_NUMBER
TEST_CASE_NAMED(FAtomicNameRelaxedPublicationTest, "System::Core::Misc::AtomicName::RelaxedPublication", "[ApplicationContextMask][EngineFilter]")
{
	if (!FPlatformProcess::SupportsMultithreading())
	{
		return;
	}

	// Use a fresh base on repeated runs and put the varying index inside the string portion,
	// not just in the suffix, so the writer constructs new name-pool entries during publication.
	static std::atomic<int32> Run{0};
	const int32 RunIndex = Run.fetch_add(1, std::memory_order_relaxed);
	std::atomic<FName> Value;
	std::atomic<bool> Done{false};
	FThread Writer(TEXT("AtomicName.RelaxedWriter"), [&]
	{
		for (int32 Index = 0; Index != 2000; ++Index)
		{
			const FName Name(*FString::Printf(TEXT("AtomicNameRelaxedRun%dEntry%d_7"), RunIndex, Index));
			Value.store(Name, std::memory_order_relaxed);
		}
		Done.store(true, std::memory_order_release);
	});

	bool bInvalidSnapshot = false;
	do
	{
		const FName Snapshot = Value.load(std::memory_order_relaxed);
		if (!Snapshot.IsNone())
		{
			const FName Reconstructed(*Snapshot.ToString());
			bInvalidSnapshot |= Snapshot != Reconstructed || !Snapshot.IsEqual(Reconstructed, ENameCase::CaseSensitive);
		}
	} while (!Done.load(std::memory_order_acquire));
	Writer.Join();
	CHECK_FALSE(bInvalidSnapshot);
	CHECK_FALSE(Value.load().IsNone());
}
#endif

#endif // WITH_TESTS
