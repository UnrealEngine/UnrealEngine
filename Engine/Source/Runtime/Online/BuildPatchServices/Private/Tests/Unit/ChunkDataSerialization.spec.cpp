// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Memory/SharedBuffer.h"
#include "Data/ChunkData.h"
#include "Common/Crypto.h"
#include "BuildPatchHash.h"
#include "Tests/TestHelpers.h"
#include "Tests/Fake/FileSystem.fake.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FChunkDataSerializationSpec, "BuildPatchServices.Unit", EAutomationTestFlags::ProductFilter | EAutomationTestFlags_ApplicationContextMask)
	// Dependencies
	TUniquePtr<BuildPatchServices::FFakeFileSystem> FakeFileSystem;
	TUniquePtr<BuildPatchServices::ICrypto> RealCrypto;

	// Serializers: RawSerializer (no encryption), EncryptedSerializer (with encryption key for writing).
	// Compression is controlled by SaveChunk vs SaveChunkUncompressed, not by the serializer.
	TUniquePtr<BuildPatchServices::IChunkDataSerialization> RawSerializer;
	TUniquePtr<BuildPatchServices::IChunkDataSerialization> EncryptedSerializer;

	// Read-side serializer (has decrypt keys but no write encryption ID)
	TUniquePtr<BuildPatchServices::IChunkDataSerialization> ReadSerializer;

	// Encryption setup
	FGuid EncryptionSecretId;
	TArray<uint8> EncryptionKey;

	// Test data
	static constexpr uint32 TestDataSize = 128 * 1024; // 128 KiB, large enough to compress
	TArray<uint8> OriginalData;
	FGuid TestChunkGuid;

	// Helper to create a chunk with known data and save it to memory
	BuildPatchServices::IChunkDataAccess* CreateTestChunk()
	{
		using namespace BuildPatchServices;
		IChunkDataAccess* Chunk = FChunkDataAccessFactory::Create(TestDataSize);
		uint8* Data;
		FChunkHeader* Header;
		Chunk->GetDataLock(&Data, &Header);
		Header->Guid = TestChunkGuid;
		Header->DataSizeUncompressed = TestDataSize;
		Header->HashType = EChunkHashFlags::RollingPoly64 | EChunkHashFlags::Sha1;
		FMemory::Memcpy(Data, OriginalData.GetData(), TestDataSize);
		Header->RollingHash = FRollingHash::GetHashForDataSet(Data, TestDataSize);
		FSHA1::HashBuffer(Data, TestDataSize, Header->SHAHash.Hash);
		Chunk->ReleaseDataLock();
		return Chunk;
	}

	// Helper to save a chunk with compression (for compressed/encrypted tests)
	TArray<uint8> SaveChunk(BuildPatchServices::IChunkDataSerialization* Serializer)
	{
		using namespace BuildPatchServices;
		TUniquePtr<IChunkDataAccess> Chunk(CreateTestChunk());
		TArray<uint8> Memory;
		const EChunkSaveResult SaveResult = Serializer->SaveToMemory(Memory, Chunk.Get());
		verify(SaveResult == EChunkSaveResult::Success);
		return Memory;
	}

	// Helper to save a chunk WITHOUT compression (for raw/uncompressed tests)
	TArray<uint8> SaveChunkUncompressed(BuildPatchServices::IChunkDataSerialization* Serializer)
	{
		using namespace BuildPatchServices;
		TUniquePtr<IChunkDataAccess> Chunk(CreateTestChunk());
		TArray<uint8> Memory;
		FMemoryWriter Writer(Memory);
		const EChunkSaveResult SaveResult = Serializer->SaveToArchiveUncompressed(Writer, Chunk.Get());
		verify(SaveResult == EChunkSaveResult::Success);
		return Memory;
	}

	// Context for ValidateAndRead + DecompressAndDecryptValidatedRead round-trip
	struct FValidateReadContext
	{
		FUniqueBuffer DestBuffer;
		FMutableMemoryView DestView;
		BuildPatchServices::FChunkHeader Header;
		FUniqueBuffer CompressedBuffer;

		explicit FValidateReadContext(uint32 DestSize)
			: DestBuffer(FUniqueBuffer::Alloc(DestSize))
			, DestView(DestBuffer.GetView())
		{
		}
	};

	// Helper to verify destination buffer matches original data
	bool VerifyData(const uint8* Buffer, uint32 Size) const
	{
		if (Size > (uint32)OriginalData.Num())
		{
			return false;
		}
		return FMemory::Memcmp(Buffer, OriginalData.GetData(), Size) == 0;
	}
END_DEFINE_SPEC(FChunkDataSerializationSpec)

void FChunkDataSerializationSpec::Define()
{
	using namespace BuildPatchServices;

	// One-time data setup
	FRollingHashConst::Init();

	TestChunkGuid = FGuid::NewGuid();

	// Fill with compressible but deterministic pattern (repeating sequence)
	OriginalData.SetNumUninitialized(TestDataSize);
	for (uint32 i = 0; i < TestDataSize; ++i)
	{
		OriginalData[i] = (uint8)(i % 251); // prime modulus for variety, still compressible
	}

	// Encryption key
	EncryptionSecretId = FGuid::NewGuid();
	EncryptionKey.SetNumZeroed(AES256_GCM_KeySizeInBytes);
	FMemory::Memset(EncryptionKey.GetData(), 0xAA, AES256_GCM_KeySizeInBytes);

	BeforeEach([this]()
	{
		FakeFileSystem.Reset(new FFakeFileSystem());
		RealCrypto.Reset(FCryptoFactory::Create());

		// Non-encrypted serializer. Compression controlled by SaveChunk vs SaveChunkUncompressed.
		FChunkDataSerializationConfig RawConfig;
		RawConfig.FeatureLevel = EFeatureLevel::StoresUninstallActions;
		RawSerializer.Reset(FChunkDataSerializationFactory::Create(FakeFileSystem.Get(), RealCrypto.Get(), RawConfig));

		// Encrypted serializer (writes with encryption). Compression controlled by save helper.
		FChunkDataSerializationConfig EncryptedConfig;
		EncryptedConfig.FeatureLevel = EFeatureLevel::ChunkEncryptionSupport;
		EncryptedConfig.EncryptionSecrets.Add(EncryptionSecretId, EncryptionKey);
		EncryptedConfig.WriteEncryptionSecretId = EncryptionSecretId;
		EncryptedSerializer.Reset(FChunkDataSerializationFactory::Create(FakeFileSystem.Get(), RealCrypto.Get(), EncryptedConfig));

		// Read-side serializer: has the decrypt key but doesn't write encrypted
		FChunkDataSerializationConfig ReadConfig;
		ReadConfig.FeatureLevel = EFeatureLevel::ChunkEncryptionSupport;
		ReadConfig.EncryptionSecrets.Add(EncryptionSecretId, EncryptionKey);
		// Note: WriteEncryptionSecretId intentionally not set
		ReadSerializer.Reset(FChunkDataSerializationFactory::Create(FakeFileSystem.Get(), RealCrypto.Get(), ReadConfig));
	});

	// ===========================================================================================
	// Priority 1: ValidateAndRead + DecompressAndDecryptValidatedRead
	// ===========================================================================================
	Describe("ValidateAndRead + DecompressAndDecryptValidatedRead", [this]()
	{
		Describe("with raw uncompressed chunk", [this]()
		{
			It("should read directly into destination buffer and verify hash", [this]()
			{
				const TArray<uint8> SavedChunk = SaveChunkUncompressed(RawSerializer.Get());
				TEST_TRUE(SavedChunk.Num() > 0);

				FMemoryReader Reader(SavedChunk);
				FValidateReadContext Ctx(TestDataSize);

				const bool bValidateResult = RawSerializer->ValidateAndRead(Reader, Ctx.DestView, Ctx.Header, Ctx.CompressedBuffer);
				if (!TEST_TRUE(bValidateResult))
				{
					return;
				}
				TEST_TRUE(Ctx.Header.Guid.IsValid());
				TEST_EQUAL(Ctx.Header.Guid, TestChunkGuid);
				// Raw data should have been read directly into destination, no compressed buffer
				TEST_EQUAL(Ctx.CompressedBuffer.GetSize(), (uint64)0);

				const bool bDecompressResult = RawSerializer->DecompressAndDecryptValidatedRead(Ctx.Header, Ctx.DestView, Ctx.CompressedBuffer);
				TEST_TRUE(bDecompressResult);
				TEST_TRUE(VerifyData((const uint8*)Ctx.DestBuffer.GetData(), TestDataSize));
			});
		});

		Describe("with compressed chunk", [this]()
		{
			It("should read into compressed buffer and decompress successfully", [this]()
			{
				const TArray<uint8> SavedChunk = SaveChunk(RawSerializer.Get());
				FMemoryReader Reader(SavedChunk);
				FValidateReadContext Ctx(TestDataSize);

				const bool bValidateResult = RawSerializer->ValidateAndRead(Reader, Ctx.DestView, Ctx.Header, Ctx.CompressedBuffer);
				if (!TEST_TRUE(bValidateResult))
				{
					return;
				}
				TEST_TRUE(Ctx.Header.Guid.IsValid());
				TEST_TRUE(EnumHasAnyFlags(Ctx.Header.StoredAs, EChunkStorageFlags::Compressed));
				TEST_TRUE(Ctx.CompressedBuffer.GetSize() > 0);

				const bool bDecompressResult = RawSerializer->DecompressAndDecryptValidatedRead(Ctx.Header, Ctx.DestView, Ctx.CompressedBuffer);
				TEST_TRUE(bDecompressResult);
				TEST_TRUE(VerifyData((const uint8*)Ctx.DestBuffer.GetData(), TestDataSize));
			});
		});

		Describe("with encrypted chunk", [this]()
		{
			It("should decrypt and verify hash", [this]()
			{
				const TArray<uint8> SavedChunk = SaveChunkUncompressed(EncryptedSerializer.Get());
				FMemoryReader Reader(SavedChunk);
				FValidateReadContext Ctx(TestDataSize);

				const bool bValidateResult = ReadSerializer->ValidateAndRead(Reader, Ctx.DestView, Ctx.Header, Ctx.CompressedBuffer);
				if (!TEST_TRUE(bValidateResult))
				{
					return;
				}
				TEST_TRUE(EnumHasAllFlags(Ctx.Header.StoredAs, EChunkStorageFlags::Encrypted));

				const bool bDecompressResult = ReadSerializer->DecompressAndDecryptValidatedRead(Ctx.Header, Ctx.DestView, Ctx.CompressedBuffer);
				TEST_TRUE(bDecompressResult);
				TEST_TRUE(VerifyData((const uint8*)Ctx.DestBuffer.GetData(), TestDataSize));
			});
		});

		Describe("with compressed + encrypted chunk", [this]()
		{
			It("should decrypt then decompress successfully", [this]()
			{
				const TArray<uint8> SavedChunk = SaveChunk(EncryptedSerializer.Get());
				FMemoryReader Reader(SavedChunk);
				FValidateReadContext Ctx(TestDataSize);

				const bool bValidateResult = ReadSerializer->ValidateAndRead(Reader, Ctx.DestView, Ctx.Header, Ctx.CompressedBuffer);
				if (!TEST_TRUE(bValidateResult))
				{
					return;
				}

				const bool bDecompressResult = ReadSerializer->DecompressAndDecryptValidatedRead(Ctx.Header, Ctx.DestView, Ctx.CompressedBuffer);
				TEST_TRUE(bDecompressResult);
				TEST_TRUE(VerifyData((const uint8*)Ctx.DestBuffer.GetData(), TestDataSize));
			});
		});

		Describe("with undersized destination buffer", [this]()
		{
			It("should still pass hash check but destination content is invalid", [this]()
			{
				// In production, the destination is always full chunk size. A smaller buffer is
				// a dead code path - hash passes (checked against CompressedBuffer) but the
				// destination gets uninitialized data. See DISTRO-11455.
				const TArray<uint8> SavedChunk = SaveChunkUncompressed(RawSerializer.Get());
				FMemoryReader Reader(SavedChunk);
				const uint32 SubChunkSize = TestDataSize / 2;
				FValidateReadContext Ctx(SubChunkSize);

				const bool bValidateResult = RawSerializer->ValidateAndRead(Reader, Ctx.DestView, Ctx.Header, Ctx.CompressedBuffer);
				if (!TEST_TRUE(bValidateResult))
				{
					return;
				}
				TEST_TRUE(Ctx.CompressedBuffer.GetSize() > 0);

				const bool bDecompressResult = RawSerializer->DecompressAndDecryptValidatedRead(Ctx.Header, Ctx.DestView, Ctx.CompressedBuffer);
				// TODO: [DISTRO-11455] DecompressAndDecryptValidatedRead should return false for a smaller buffer.
				TEST_TRUE(bDecompressResult);
			});
		});

		Describe("with corrupt data", [this]()
		{
			It("should fail hash check on tampered data", [this]()
			{
				TArray<uint8> SavedChunk = SaveChunkUncompressed(RawSerializer.Get());

				// Tamper with the data portion (after the header)
				if (SavedChunk.Num() > 100)
				{
					SavedChunk[SavedChunk.Num() - 1] ^= 0xFF;
				}

				FMemoryReader Reader(SavedChunk);
				FValidateReadContext Ctx(TestDataSize);

				const bool bValidateResult = RawSerializer->ValidateAndRead(Reader, Ctx.DestView, Ctx.Header, Ctx.CompressedBuffer);
				TEST_TRUE(bValidateResult); // ValidateAndRead succeeds (it just reads)

				const bool bDecompressResult = RawSerializer->DecompressAndDecryptValidatedRead(Ctx.Header, Ctx.DestView, Ctx.CompressedBuffer);
				TEST_FALSE(bDecompressResult); // Hash verification should fail
			});
		});

		Describe("with missing encryption key", [this]()
		{
			It("should fail decryption gracefully", [this]()
			{
				const TArray<uint8> SavedChunk = SaveChunkUncompressed(EncryptedSerializer.Get());

				// Create a reader serializer WITHOUT the encryption key
				FChunkDataSerializationConfig NoKeyConfig;
				NoKeyConfig.FeatureLevel = EFeatureLevel::ChunkEncryptionSupport;
				TUniquePtr<IChunkDataSerialization> NoKeySerializer(
					FChunkDataSerializationFactory::Create(FakeFileSystem.Get(), RealCrypto.Get(), NoKeyConfig));

				FMemoryReader Reader(SavedChunk);
				FValidateReadContext Ctx(TestDataSize);

				const bool bValidateResult = NoKeySerializer->ValidateAndRead(Reader, Ctx.DestView, Ctx.Header, Ctx.CompressedBuffer);
				TEST_TRUE(bValidateResult); // Read succeeds, data is just encrypted bytes

				AddExpectedError(TEXT("Decryption failed for chunk"), EAutomationExpectedErrorFlags::Contains);
				const bool bDecompressResult = NoKeySerializer->DecompressAndDecryptValidatedRead(Ctx.Header, Ctx.DestView, Ctx.CompressedBuffer);
				TEST_FALSE(bDecompressResult); // Decryption should fail - no key
			});
		});

		Describe("with truncated archive", [this]()
		{
			It("should return false from ValidateAndRead", [this]()
			{
				TArray<uint8> SavedChunk = SaveChunkUncompressed(RawSerializer.Get());
				SavedChunk.SetNum(10); // Truncate to less than minimum header

				FMemoryReader Reader(SavedChunk);
				FValidateReadContext Ctx(TestDataSize);

				AddExpectedError(TEXT("Failed to validate chunk"), EAutomationExpectedErrorFlags::Contains);
				const bool bValidateResult = RawSerializer->ValidateAndRead(Reader, Ctx.DestView, Ctx.Header, Ctx.CompressedBuffer);
				TEST_FALSE(bValidateResult);
			});
		});
	});

	// ===========================================================================================
	// Priority 2: Wrapper methods
	// ===========================================================================================
	Describe("LoadFromMemory", [this]()
	{
		It("should load raw chunk and return valid IChunkDataAccess", [this]()
		{
			const TArray<uint8> SavedChunk = SaveChunkUncompressed(RawSerializer.Get());

			EChunkLoadResult LoadResult;
			TUniquePtr<IChunkDataAccess> Loaded(RawSerializer->LoadFromMemory(SavedChunk, LoadResult));
			TEST_EQUAL(LoadResult, EChunkLoadResult::Success);
			if (!TEST_NOT_NULL(Loaded.Get()))
			{
				return;
			}

			const uint8* Data;
			const FChunkHeader* Header;
			Loaded->GetDataLock(&Data, &Header);
			TEST_EQUAL(Header->Guid, TestChunkGuid);
			TEST_TRUE(VerifyData(Data, Header->DataSizeUncompressed));
			Loaded->ReleaseDataLock();
		});

		It("should load compressed chunk successfully", [this]()
		{
			const TArray<uint8> SavedChunk = SaveChunk(RawSerializer.Get());

			EChunkLoadResult LoadResult;
			TUniquePtr<IChunkDataAccess> Loaded(RawSerializer->LoadFromMemory(SavedChunk, LoadResult));
			TEST_EQUAL(LoadResult, EChunkLoadResult::Success);
			if (!TEST_NOT_NULL(Loaded.Get()))
			{
				return;
			}

			const uint8* Data;
			const FChunkHeader* Header;
			Loaded->GetDataLock(&Data, &Header);
			TEST_EQUAL(Header->Guid, TestChunkGuid);
			TEST_TRUE(VerifyData(Data, Header->DataSizeUncompressed));
			Loaded->ReleaseDataLock();
		});

		It("should report HashCheckFailed on corrupt data", [this]()
		{
			TArray<uint8> SavedChunk = SaveChunkUncompressed(RawSerializer.Get());

			// Corrupt the data section
			if (SavedChunk.Num() > 100)
			{
				SavedChunk[SavedChunk.Num() - 1] ^= 0xFF;
			}

			EChunkLoadResult LoadResult;
			TUniquePtr<IChunkDataAccess> Loaded(RawSerializer->LoadFromMemory(SavedChunk, LoadResult));
			TEST_EQUAL(LoadResult, EChunkLoadResult::HashCheckFailed);
			TEST_NULL(Loaded.Get());
		});

		It("should return MissingSecretKey with encrypted data when key is unavailable", [this]()
		{
			// Save a compressed+encrypted chunk (typical production scenario).
			const TArray<uint8> SavedChunk = SaveChunk(EncryptedSerializer.Get());

			// Create a serializer WITHOUT the encryption key
			FChunkDataSerializationConfig NoKeyConfig;
			NoKeyConfig.FeatureLevel = EFeatureLevel::ChunkEncryptionSupport;
			TUniquePtr<IChunkDataSerialization> NoKeySerializer(
				FChunkDataSerializationFactory::Create(FakeFileSystem.Get(), RealCrypto.Get(), NoKeyConfig));

			EChunkLoadResult LoadResult;
			TUniquePtr<IChunkDataAccess> Loaded(NoKeySerializer->LoadFromMemory(SavedChunk, LoadResult));
			TEST_EQUAL(LoadResult, EChunkLoadResult::MissingSecretKey);
			if (!TEST_NOT_NULL(Loaded.Get()))
			{
				return;
			}

			// The returned data should preserve the encrypted chunk for later decryption.
			const uint8* Data;
			const FChunkHeader* Header;
			Loaded->GetDataLock(&Data, &Header);
			TEST_EQUAL(Header->Guid, TestChunkGuid);
			TEST_TRUE(EnumHasAllFlags(Header->StoredAs, EChunkStorageFlags::Encrypted));
			TEST_TRUE(Header->DataSizeCompressed > 0u);
			Loaded->ReleaseDataLock();
		});
	});

	Describe("LoadFromArchive", [this]()
	{
		It("should load from a reading archive", [this]()
		{
			const TArray<uint8> SavedChunk = SaveChunkUncompressed(RawSerializer.Get());
			FMemoryReader Reader(SavedChunk);

			EChunkLoadResult LoadResult;
			TUniquePtr<IChunkDataAccess> Loaded(RawSerializer->LoadFromArchive(Reader, LoadResult));
			TEST_EQUAL(LoadResult, EChunkLoadResult::Success);
			if (!TEST_NOT_NULL(Loaded.Get()))
			{
				return;
			}

			const uint8* Data;
			const FChunkHeader* Header;
			Loaded->GetDataLock(&Data, &Header);
			TEST_EQUAL(Header->Guid, TestChunkGuid);
			TEST_TRUE(VerifyData(Data, Header->DataSizeUncompressed));
			Loaded->ReleaseDataLock();
		});

		It("should return BadArchive for a saving archive", [this]()
		{
			TArray<uint8> WriteDummy;
			FMemoryWriter Writer(WriteDummy);

			EChunkLoadResult LoadResult;
			TUniquePtr<IChunkDataAccess> Loaded(RawSerializer->LoadFromArchive(Writer, LoadResult));
			TEST_EQUAL(LoadResult, EChunkLoadResult::BadArchive);
			TEST_NULL(Loaded.Get());
		});
	});

	Describe("LoadFromFile", [this]()
	{
		It("should load chunk via FileSystem and return valid data", [this]()
		{
			TArray<uint8> SavedChunk = SaveChunkUncompressed(RawSerializer.Get());

			// Write the chunk through the fake file system so the path gets normalized consistently
			const FString TestFilename = TEXT("/TestChunkFile.chunk");
			{
				TUniquePtr<FArchive> FileWriter = FakeFileSystem->CreateFileWriter(*TestFilename);
				FileWriter->Serialize(SavedChunk.GetData(), SavedChunk.Num());
				FileWriter->Close();
			}

			EChunkLoadResult LoadResult;
			TUniquePtr<IChunkDataAccess> Loaded(RawSerializer->LoadFromFile(TestFilename, LoadResult));
			TEST_EQUAL(LoadResult, EChunkLoadResult::Success);
			if (!TEST_NOT_NULL(Loaded.Get()))
			{
				return;
			}

			const uint8* Data;
			const FChunkHeader* Header;
			Loaded->GetDataLock(&Data, &Header);
			TEST_EQUAL(Header->Guid, TestChunkGuid);
			TEST_TRUE(VerifyData(Data, Header->DataSizeUncompressed));
			Loaded->ReleaseDataLock();
		});

		It("should return OpenFileFail for missing file", [this]()
		{
			// Don't add any file to DiskData - FFakeFileSystem will return nullptr
			EChunkLoadResult LoadResult;
			TUniquePtr<IChunkDataAccess> Loaded(RawSerializer->LoadFromFile(TEXT("/NonExistent.chunk"), LoadResult));
			TEST_EQUAL(LoadResult, EChunkLoadResult::OpenFileFail);
			TEST_NULL(Loaded.Get());
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
