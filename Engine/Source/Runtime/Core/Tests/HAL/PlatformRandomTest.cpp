// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TESTS

#include "CoreTypes.h"
#include "HAL/PlatformMisc.h"
#include "HAL/UnrealMemory.h"
#include "Misc/Guid.h"
#include "Tests/TestHarnessAdapter.h"

namespace UE::Core::Private::PlatformRandomTest
{
	// The sizes cross the per-call limits of some platform sources.
	static void TestRandomBytes(void (*GetBytes)(void*, SIZE_T))
	{
		constexpr uint8 Sentinel = 0xA5;
		constexpr SIZE_T Sizes[] = { 0, 1, 7, 8, 9, 16, 63, 64, 65, 257, 1000 };
		for (const SIZE_T Size : Sizes)
		{
			uint8 First[1001];
			uint8 Second[1001];
			FMemory::Memset(First, Sentinel, sizeof(First));
			FMemory::Memset(Second, Sentinel, sizeof(Second));

			GetBytes(First, Size);
			GetBytes(Second, Size);
			CHECK(First[Size] == Sentinel);
			CHECK(Second[Size] == Sentinel);
			if (Size >= 16)
			{
				CHECK(FMemory::Memcmp(First, Second, Size) != 0);
				CHECK(FMemory::Memcmp(First + Size - 16, Second + Size - 16, 16) != 0);
			}
			else if (Size > 0)
			{
				// A short request can match the sentinel by chance, so retry a few times before failing.
				bool bWroteAny = false;
				for (int32 Attempt = 0; Attempt < 8 && !bWroteAny; ++Attempt)
				{
					FMemory::Memset(First, Sentinel, Size);
					GetBytes(First, Size);
					for (SIZE_T Index = 0; Index < Size; ++Index)
					{
						bWroteAny |= First[Index] != Sentinel;
					}
				}
				CHECK(bWroteAny);
			}
		}
	}
}

TEST_CASE_NAMED(FPlatformMiscRandomBytesTest, "System::Core::HAL::PlatformMisc::RandomBytes", "[ApplicationContextMask][SmokeFilter]")
{
	using namespace UE::Core::Private::PlatformRandomTest;
	TestRandomBytes(&FPlatformMisc::GetFastRandomBytes);
	TestRandomBytes(&FPlatformMisc::GetSecureRandomBytes);
	TestRandomBytes(&FGenericPlatformMisc::GetFastRandomBytes);
}

TEST_CASE_NAMED(FGenericPlatformMiscCreateGuidTest, "System::Core::HAL::PlatformMisc::GenericCreateGuid", "[ApplicationContextMask][SmokeFilter]")
{
	FGuid First;
	FGuid Second;
	FGenericPlatformMisc::CreateGuid(First);
	FGenericPlatformMisc::CreateGuid(Second);
	CHECK(First != Second);
	for (const FGuid& Guid : { First, Second })
	{
		CHECK(((Guid.B >> 12) & 0xf) == 4);
		CHECK((Guid.C >> 30) == 0b10);
	}
}

#endif // WITH_TESTS
