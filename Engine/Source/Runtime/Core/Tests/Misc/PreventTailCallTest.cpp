// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/PreventTailCall.h"

#include "CoreTypes.h"

#if WITH_TESTS

#include "Tests/TestHarnessAdapter.h"

namespace UE::PreventTailCallTest
{

static volatile int32 GSink = 0;

FORCENOINLINE static void* Inner(int32 Value)
{
	GSink = GSink + Value;
	return PLATFORM_RETURN_ADDRESS();
}

FORCENOINLINE static void* Outer(void*& OutOuterReturnAddress, int32 Value)
{
	OutOuterReturnAddress = PLATFORM_RETURN_ADDRESS();
	void* InnerReturnAddress = Inner(Value + 1);
	UE::PreventTailCall();
	return InnerReturnAddress;
}

} // UE::PreventTailCallTest

TEST_CASE_NAMED(FPreventTailCallTest, "System::Core::Misc::PreventTailCall", "[ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::PreventTailCallTest;

	// A tail call from Outer to Inner would make Inner return directly to this function, to the same address as Outer.
	void* OuterReturnAddress = nullptr;
	void* InnerReturnAddress = Outer(OuterReturnAddress, 1);
	CHECK(OuterReturnAddress != nullptr);
	CHECK(InnerReturnAddress != nullptr);
	CHECK(InnerReturnAddress != OuterReturnAddress);
}

#endif // WITH_TESTS
