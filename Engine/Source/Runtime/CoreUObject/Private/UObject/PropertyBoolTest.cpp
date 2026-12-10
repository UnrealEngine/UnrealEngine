// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/PlatformMemory.h"
#include "Misc/ScopeExit.h"
#include "Serialization/ArchiveCountMem.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "UObject/UnrealType.h"

// Save workers serialize shared objects concurrently, so an archive that does not load must not store into the bool's
// byte even when the value is unchanged: the store can overwrite a neighbouring bitfield that another thread writes.
// The byte is on a read-only page, so a store faults. Not EngineFilter because a regression crashes instead of failing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBoolPropertyNonLoadingSerializeDoesNotWriteTest,
	"System.CoreUObject.BoolProperty.NonLoadingSerializeDoesNotWrite",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FBoolPropertyNonLoadingSerializeDoesNotWriteTest::RunTest(const FString& Parameters)
{
	const SIZE_T PageSize = FPlatformMemory::GetConstants().PageSize;
	uint8* Value = static_cast<uint8*>(FPlatformMemory::BinnedAllocFromOS(PageSize));
	*Value = 0x01;
	ON_SCOPE_EXIT
	{
		FPlatformMemory::PageProtect(Value, PageSize, true, true);
		FPlatformMemory::BinnedFreeToOS(Value, PageSize);
	};
	if (!FPlatformMemory::PageProtect(Value, PageSize, true, false))
	{
		AddInfo(TEXT("Skipped: the platform cannot make pages read-only."));
		return true;
	}

	// A standalone FBoolProperty is a one-byte bitfield at offset 0, the case that raced.
	FBoolProperty Property(FFieldVariant(), FName("bValue"));
	FArchiveCountMem CountingArchive(nullptr);
	FStructuredArchiveFromArchive StructuredArchive(CountingArchive);
	Property.SerializeItem(StructuredArchive.GetSlot(), Value, nullptr);

	UTEST_EQUAL(TEXT("Serializing with a counting archive leaves the value unchanged"), *Value, uint8(0x01));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
