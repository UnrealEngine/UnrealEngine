// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Check the opposite include order from AtomicNameTest.cpp.
#include <atomic>
#include "UObject/NameTypes.h"

#if WITH_TESTS

#include "Tests/TestHarnessAdapter.h"

static_assert(sizeof(std::atomic<FName>) == sizeof(uint64));
static_assert(std::atomic<FName>::is_always_lock_free);

TEST_CASE_NAMED(FAtomicNameIncludeOrderTest, "System::Core::Misc::AtomicName::IncludeOrder", "[ApplicationContextMask][EngineFilter]")
{
	static constinit std::atomic<FName> DefaultName;
	CHECK(DefaultName.load().IsNone());

	const FName Name(TEXT("AtomicNameIncludeOrder_17"));
	std::atomic<FName> Initialized(Name);
	CHECK(Initialized.load() == Name);
	CHECK(Initialized.load().IsEqual(Name, ENameCase::CaseSensitive));
	Initialized.store(NAME_None);
	CHECK(Initialized.load().IsNone());
}

#endif // WITH_TESTS
