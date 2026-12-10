// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS
#include "TestHarness.h"
#include "Misc/ScopeExit.h"
#include "Serialization/ArchiveUObject.h"
#include "UObject/Class.h"
#include "UObject/ObjectPtr.h"
#include "UObject/Package.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif

// Saving reference collectors (FImportExportCollector, FReferencerFinder) run while save workers read the same objects, so a reference-modifying
// archive that leaves a reference unchanged must not store it back. A store of the same value leaves the bytes unchanged, so the
// test watches the page for writes, which only Windows can report without faulting.
TEST_CASE("CoreUObject::FArchiveUObject::ReferenceModifyingArchiveDoesNotWriteUnchangedObjectPtr", "[CoreUObject][Serialization]")
{
#if PLATFORM_WINDOWS
	class FUnchangedReferenceArchive final : public FArchiveUObject
	{
	public:
		FUnchangedReferenceArchive()
		{
			ArIsModifyingWeakAndStrongReferences = true;
		}
	};

	SYSTEM_INFO SystemInfo;
	::GetSystemInfo(&SystemInfo);
	const SIZE_T PageSize = SystemInfo.dwPageSize;
	void* Page = ::VirtualAlloc(nullptr, PageSize, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE);
	if (!Page)
	{
		WARN("Skipped: write-watched memory is not available.");
		return;
	}
	ON_SCOPE_EXIT
	{
		::VirtualFree(Page, 0, MEM_RELEASE);
	};

	FObjectPtr* Reference = new (Page) FObjectPtr(UPackage::StaticClass());
	REQUIRE(::ResetWriteWatch(Page, PageSize) == 0);

	FUnchangedReferenceArchive Archive;
	Archive << *Reference;

	void* WrittenPages[1] = {};
	::ULONG_PTR WrittenPageCount = UE_ARRAY_COUNT(WrittenPages);
	::DWORD Granularity = 0;
	REQUIRE(::GetWriteWatch(0, Page, PageSize, WrittenPages, &WrittenPageCount, &Granularity) == 0);
	CHECK(WrittenPageCount == 0);
#else
	WARN("Skipped: needs write-watched memory, which only Windows provides.");
#endif
}
#endif // WITH_LOW_LEVEL_TESTS
