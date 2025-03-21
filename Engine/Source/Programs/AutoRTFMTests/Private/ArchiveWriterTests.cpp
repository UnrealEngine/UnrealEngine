// Copyright Epic Games, Inc. All Rights Reserved.

#include "Catch2Includes.h"
#include "AutoRTFM/AutoRTFM.h"
#include "AutoRTFM/AutoRTFMTesting.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/TransactionallySafeArchiveWriter.h"

/**
 * This test class wraps an FMemoryWriter, but check-fails if Serialize is ever called
 * from within a transaction. This will cause our tests to fail if we violate the
 * transactional boundary.
 */
class FCheckingMemoryWriter : public FMemoryWriter
{
	using Super = FMemoryWriter;

public:
	using Super::Super;

	virtual FString GetArchiveName() const override
	{
		return TEXT("FCheckingMemoryWriter");
	}

	virtual void Serialize(void* Data, int64 Num) override
	{
		check(!AutoRTFM::IsTransactional());
		Super::Serialize(Data, Num);
	}
};

static void SerializeData(FArchive& Archive)
{
	// Serializes various data into the archive: short, packed int, bool, bit-array, string.
	uint16 Short = 123;
	Archive << Short;
	uint32 PackedUint = 4567;
	Archive.SerializeIntPacked(PackedUint);
	bool Boolean = true;
	Archive << Boolean;
	uint32 Bits = 0x55555555;
	Archive.SerializeBits(&Bits, 11);
	FString("Hello").SerializeAsANSICharArray(Archive);
}

TEST_CASE("TransactionallySafeArchiveWriter.MatchesMemoryWriter")
{
	// This test verifies that a variety of serialization methods (via SerializeData) work as designed.

	TArray<uint8> NormalStorage;
	FMemoryWriter MemoryWriter(NormalStorage);
	SerializeData(MemoryWriter);

	SECTION("Write")
	{
		TArray<uint8> TSStorage;
		FTransactionallySafeArchiveWriter SafeWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));
		SerializeData(SafeWriter);

		REQUIRE(TSStorage == NormalStorage);
	}

	SECTION("Ctor, Commit(Write)")
	{
		TArray<uint8> TSStorage;
		FTransactionallySafeArchiveWriter SafeWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));

		AutoRTFM::Testing::Commit([&]
		{
			SerializeData(SafeWriter);

			// The FTransactionallySafeArchiveWriter must defer writes into the backing storage.
			REQUIRE(TSStorage.IsEmpty());
		});

		REQUIRE(TSStorage == NormalStorage);
	}

	SECTION("Commit(Ctor, Write)")
	{
		TArray<uint8> TSStorage;

		AutoRTFM::Testing::Commit([&]
		{
			FTransactionallySafeArchiveWriter SafeWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));
			SerializeData(SafeWriter);
		});

		REQUIRE(TSStorage == NormalStorage);
	}
}

TEST_CASE("TransactionallySafeArchiveWriter.CommitAndAbortWork")
{
	// This test verifies that different patterns of construction, committing, and aborting
	// all yield the expected result.

	TArray<uint8> NormalStorage;
	FMemoryWriter MemoryWriter(NormalStorage);
	FString("Hello").SerializeAsANSICharArray(MemoryWriter);

	SECTION("Ctor, Write, Abort(Write)")
	{
		TArray<uint8> TSStorage;
		FTransactionallySafeArchiveWriter SafeWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));

		FString("Hello").SerializeAsANSICharArray(SafeWriter);

		AutoRTFM::Testing::Abort([&]
		{
			FString("World").SerializeAsANSICharArray(SafeWriter);
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(TSStorage == NormalStorage);
	}

	SECTION("Ctor, Commit(Write, Abort(Write))")
	{
		TArray<uint8> TSStorage;
		FTransactionallySafeArchiveWriter SafeWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));

		AutoRTFM::Testing::Commit([&]
		{
			FString("Hello").SerializeAsANSICharArray(SafeWriter);

			AutoRTFM::Testing::Abort([&]
			{
				FString("World").SerializeAsANSICharArray(SafeWriter);
				AutoRTFM::AbortTransaction();
			});
		});

		REQUIRE(TSStorage == NormalStorage);
	}

	SECTION("Commit(Ctor, Write, Abort(Write))")
	{
		TArray<uint8> TSStorage;

		AutoRTFM::Testing::Commit([&]
		{
			FTransactionallySafeArchiveWriter SafeWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));
			FString("Hello").SerializeAsANSICharArray(SafeWriter);

			AutoRTFM::Testing::Abort([&]
			{
				FString("World").SerializeAsANSICharArray(SafeWriter);
				AutoRTFM::AbortTransaction();
			});
		});

		REQUIRE(TSStorage == NormalStorage);
	}

	SECTION("Ctor, Commit(Abort(Write), Write)")
	{
		TArray<uint8> TSStorage;
		FTransactionallySafeArchiveWriter SafeWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));

		AutoRTFM::Testing::Commit([&]
		{
			AutoRTFM::Testing::Abort([&]
			{
				FString("World").SerializeAsANSICharArray(SafeWriter);
				AutoRTFM::AbortTransaction();
			});

			FString("Hello").SerializeAsANSICharArray(SafeWriter);
		});

		REQUIRE(TSStorage == NormalStorage);
	}

	SECTION("Commit(Ctor, Abort(Write), Write)")
	{
		TArray<uint8> TSStorage;

		AutoRTFM::Testing::Commit([&]
		{
			FTransactionallySafeArchiveWriter SafeWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));

			AutoRTFM::Testing::Abort([&]
			{
				FString("World").SerializeAsANSICharArray(SafeWriter);
				AutoRTFM::AbortTransaction();
			});

			FString("Hello").SerializeAsANSICharArray(SafeWriter);
		});

		REQUIRE(TSStorage == NormalStorage);
	}

	SECTION("Commit(Ctor, Abort(Write), Write)")
	{
		TArray<uint8> TSStorage;

		AutoRTFM::Testing::Commit([&]
		{
			FTransactionallySafeArchiveWriter SafeWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));

			AutoRTFM::Testing::Abort([&]
			{
				FString("World").SerializeAsANSICharArray(SafeWriter);
				AutoRTFM::AbortTransaction();
			});

			FString("Hello").SerializeAsANSICharArray(SafeWriter);
		});

		REQUIRE(TSStorage == NormalStorage);
	}

	SECTION("Ctor, Write, Abort(Commit(Write)))")
	{
		TArray<uint8> TSStorage;
		FTransactionallySafeArchiveWriter SafeWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));

		FString("Hello").SerializeAsANSICharArray(SafeWriter);

		AutoRTFM::Testing::Abort([&]
		{
			AutoRTFM::Testing::Commit([&]
			{
				FString("World").SerializeAsANSICharArray(SafeWriter);
			});
			AutoRTFM::AbortTransaction();
		});

		REQUIRE(TSStorage == NormalStorage);
	}
}

TEST_CASE("TransactionallySafeArchiveWriter.MixingWrites")
{
	// This test verifies that an archive writes can be mixed between the transactionally-safe
	// writer and its wrapped archive, using Release() to take the archive back as needed.

	TArray<uint8> NormalStorage;
	FMemoryWriter MemoryWriter(NormalStorage);
	FString("Hello").SerializeAsANSICharArray(MemoryWriter);
	FString("World").SerializeAsANSICharArray(MemoryWriter);

	SECTION("Wrap, Write, Release, Write")
	{
		TArray<uint8> TSStorage;
		FTransactionallySafeArchiveWriter SafeWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));
		FString("Hello").SerializeAsANSICharArray(SafeWriter);

		TUniquePtr<FArchive> ReleasedWriter = SafeWriter.Release();
		FString("World").SerializeAsANSICharArray(*ReleasedWriter);

		REQUIRE(TSStorage == NormalStorage);
	}

	SECTION("Wrap, Commit(Write), Release, Write")
	{
		TArray<uint8> TSStorage;
		FTransactionallySafeArchiveWriter SafeWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));

		AutoRTFM::Testing::Commit([&]
		{
			FString("Hello").SerializeAsANSICharArray(SafeWriter);
		});

		TUniquePtr<FArchive> ReleasedWriter = SafeWriter.Release();
		FString("World").SerializeAsANSICharArray(*ReleasedWriter);

		REQUIRE(TSStorage == NormalStorage);
	}

	SECTION("Write, Wrap, Commit(Write), Release")
	{
		TArray<uint8> TSStorage;
		TUniquePtr<FCheckingMemoryWriter> CheckingWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));

		FString("Hello").SerializeAsANSICharArray(*CheckingWriter);

		FTransactionallySafeArchiveWriter SafeWriter(MoveTemp(CheckingWriter));

		AutoRTFM::Testing::Commit([&]
		{
			FString("World").SerializeAsANSICharArray(SafeWriter);
		});

		REQUIRE(TSStorage == NormalStorage);

		SafeWriter.Release();

		REQUIRE(TSStorage == NormalStorage);
	}

	SECTION("Write, Wrap, Release, Write")
	{
		TArray<uint8> TSStorage;
		TUniquePtr<FCheckingMemoryWriter> CheckingWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));

		FString("Hello").SerializeAsANSICharArray(*CheckingWriter);

		FTransactionallySafeArchiveWriter SafeWriter(MoveTemp(CheckingWriter));
		TUniquePtr<FArchive> ReleasedWriter = SafeWriter.Release();

		FString("World").SerializeAsANSICharArray(*ReleasedWriter);

		REQUIRE(TSStorage == NormalStorage);
	}
}

TEST_CASE("TransactionallySafeArchiveWriter.OnCommitWorks")
{
	TArray<uint8> NormalStorage;
	FMemoryWriter MemoryWriter(NormalStorage);
	FString("One").SerializeAsANSICharArray(MemoryWriter);
	FString("Two").SerializeAsANSICharArray(MemoryWriter);
	FString("Three").SerializeAsANSICharArray(MemoryWriter);

	SECTION("Commit(OnCommit)")
	{
		TArray<uint8> TSStorage;
		FTransactionallySafeArchiveWriter SafeWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));

		AutoRTFM::Testing::Commit([&]
		{
			AutoRTFM::OnCommit([&]
			{
				FString("One").SerializeAsANSICharArray(SafeWriter);
				FString("Two").SerializeAsANSICharArray(SafeWriter);
				FString("Three").SerializeAsANSICharArray(SafeWriter);
			});
		});

		REQUIRE(TSStorage == NormalStorage);
	}


	SECTION("Write, Commit(Write, OnCommit)")
	{
		TArray<uint8> TSStorage;
		FTransactionallySafeArchiveWriter SafeWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));

		FString("One").SerializeAsANSICharArray(SafeWriter);

		AutoRTFM::Testing::Commit([&]
		{
			FString("Two").SerializeAsANSICharArray(SafeWriter);

			AutoRTFM::OnCommit([&]
			{
				FString("Three").SerializeAsANSICharArray(SafeWriter);
			});
		});

		REQUIRE(TSStorage == NormalStorage);
	}

	SECTION("Commit(OnCommit, Write), Write")
	{
		TArray<uint8> TSStorage;
		FTransactionallySafeArchiveWriter SafeWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));

		AutoRTFM::Testing::Commit([&]
		{
			AutoRTFM::OnCommit([&]
			{
				FString("Two").SerializeAsANSICharArray(SafeWriter);
			});

			FString("One").SerializeAsANSICharArray(SafeWriter);
		});

		FString("Three").SerializeAsANSICharArray(SafeWriter);

		REQUIRE(TSStorage == NormalStorage);
	}

	SECTION("Commit(OnCommit, Write, OnCommit)")
	{
		TArray<uint8> TSStorage;
		FTransactionallySafeArchiveWriter SafeWriter(MakeUnique<FCheckingMemoryWriter>(TSStorage));

		AutoRTFM::Testing::Commit([&]
		{
			AutoRTFM::OnCommit([&]
			{
				FString("Two").SerializeAsANSICharArray(SafeWriter);
			});

			FString("One").SerializeAsANSICharArray(SafeWriter);

			AutoRTFM::OnCommit([&]
			{
				FString("Three").SerializeAsANSICharArray(SafeWriter);
			});
		});

		REQUIRE(TSStorage == NormalStorage);
	}
}