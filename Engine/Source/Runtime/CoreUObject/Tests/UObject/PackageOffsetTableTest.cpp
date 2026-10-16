// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TESTS

#include "Serialization/MemoryReader.h"
#include "Tests/TestHarnessAdapter.h"
#include "UObject/PackageOffsetTable.h"

TEST_CASE_NAMED(FPackageOffsetTableTest, "CoreUObject::PackageOffsetTable", "[Core][UObject][EngineFilter]")
{
	SECTION("A read that would align past the end of the archive fails without seeking there")
	{
		// File archives treat a seek past the end as fatal; a corrupt offset in the last bytes must not get that far
		TArray<uint8> Short;
		Short.SetNumZeroed(5);
		FMemoryReader Ar(Short, /*bIsPersistent*/ true);
		Ar.Seek(Short.Num());
		FPackageOffsetTable Table;
		CHECK_FALSE(Table.Read(Ar));
		CHECK(Ar.Tell() <= Ar.TotalSize());
	}
}

#endif // WITH_TESTS
