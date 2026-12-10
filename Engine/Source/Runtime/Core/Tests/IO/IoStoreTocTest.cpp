// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Algo/Compare.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "IO/IoDirectoryIndex.h"
#include "IO/IoDispatcher.h"
#include "IO/IoHash.h"
#include "IO/IoStore.h"
#include "Misc/AESCTR.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "TestHarness.h"
#include "TestMacros/Assertions.h"
#include <catch2/generators/catch_generators.hpp>

namespace UE::IO::IoStoreTocTest
{

static FAES::FAESKey MakeKey(uint8 Seed)
{
	FAES::FAESKey Key;

	for (int32 Idx = 0; Idx < FAES::FAESKey::KeySize; ++Idx)
	{
		Key.Key[Idx] = uint8(Seed + Idx * 7 + 1);
	}

	return Key;
}

static const FGuid TestKeyGuid(0x11111111, 0x22222222, 0x33333333, 0x44444444);
static constexpr uint32 TestCompressionBlockSize = 64 << 10;

/** Plaintext TOC sections the test builds and expects to read back. */
struct FTestToc
{
	TArray<FIoChunkId> ChunkIds;
	TArray<FIoOffsetAndLength> ChunkOffsetLengths;
	TArray<FIoStoreTocCompressedBlockEntry> CompressionBlocks;
	TArray<FIoStoreEncryptionIV> BlockIVs;
	TArray<FIoStoreTocEntryMeta> ChunkMetas;
	TArray<FIoStoreTocSourceHashEntry> SourceHashes;
	TArray<uint8> DirectoryIndex;
	TArray<FString> FileNames;
};

/** One compression block per chunk, every third chunk has a source hash. */
static FTestToc BuildTestToc(int32 EntryCount, bool bIndexed, bool bWithSourceHashes, bool bWithBlockIVs)
{
	FTestToc Toc;

	for (int32 Idx=0; Idx<EntryCount; ++Idx)
	{
		const FIoChunkId ChunkId = CreateIoChunkId(uint64(Idx + 1) * 0x9E3779B97F4A7C15ull, 0, EIoChunkType::ExportBundleData);

		Toc.ChunkIds.Add(ChunkId);

		const uint64 Size = 1024 + Idx;

		Toc.ChunkOffsetLengths.Emplace(uint64(Idx) * TestCompressionBlockSize, Size);

		FIoStoreTocCompressedBlockEntry& Block = Toc.CompressionBlocks.AddZeroed_GetRef();

		Block.SetOffset(uint64(Idx) * 4096);
		Block.SetCompressedSize(uint32(Size));
		Block.SetUncompressedSize(uint32(Size));
		Block.SetCompressionMethodIndex(0);

		if (bWithBlockIVs)
		{
			FIoStoreEncryptionIV& IV = Toc.BlockIVs.AddDefaulted_GetRef();

			for (int32 Byte=0; Byte<FIoStoreEncryptionIV::SizeInBytes; ++Byte)
			{
				IV.Bytes[Byte] = uint8(Idx + Byte);
			}
		}

		FIoStoreTocEntryMeta& Meta = Toc.ChunkMetas.AddDefaulted_GetRef();

		Meta.IoChunkHash = FIoHash::HashBuffer(&Idx, sizeof(Idx));

		if (bWithSourceHashes && (Idx % 3) == 0)
		{
			Meta.Flags = FIoStoreTocEntryMetaFlags::HasSourceHash;

			FIoStoreTocSourceHashEntry& Entry = Toc.SourceHashes.AddDefaulted_GetRef();

			Entry.ChunkId = ChunkId;

			const int32 Salted = Idx ^ 0x5A5A;

			Entry.SourceHash = FIoHash::HashBuffer(&Salted, sizeof(Salted));
		}
	}

	Toc.SourceHashes.Sort([](const FIoStoreTocSourceHashEntry& A, const FIoStoreTocSourceHashEntry& B) { return A.ChunkId < B.ChunkId; });

	if (bIndexed)
	{
		FIoDirectoryIndexWriter Writer;

		Writer.SetMountPoint(TEXT("../../../TestPlugin/"));

		for (int32 Index = 0; Index < EntryCount; ++Index)
		{
			FString FileName = FString::Printf(TEXT("../../../TestPlugin/Content/Dir%d/Asset_%d.uasset"), Index % 4, Index);
			const uint32 FileEntry = Writer.AddFile(FileName);

			Writer.SetFileUserData(FileEntry, Index);
			Toc.FileNames.Add(MoveTemp(FileName));
		}

		Writer.Flush(Toc.DirectoryIndex, FAES::FAESKey());
	}

	return Toc;
}

static FIoStoreTocResource MakeResource(const FTestToc& Toc)
{
	FIoStoreTocResource Resource;

	Resource.ChunkIds = Toc.ChunkIds;
	Resource.ChunkOffsetLengths = Toc.ChunkOffsetLengths;
	Resource.CompressionBlocks = Toc.CompressionBlocks;
	Resource.EncryptionIVs = Toc.BlockIVs;
	Resource.ChunkMetas = Toc.ChunkMetas;
	Resource.SourceHashes = Toc.SourceHashes;
	Resource.DirectoryIndexBuffer = Toc.DirectoryIndex;

	return Resource;
}

static FIoContainerSettings MakeSettings(EIoEncryptionMethod Method, bool bIndexed, const FAES::FAESKey& Key)
{
	FIoContainerSettings Settings;

	Settings.ContainerId = FIoContainerId::FromName(TEXT("IoStoreTocTest"));
	Settings.ContainerFlags = bIndexed ? EIoContainerFlags::Indexed : EIoContainerFlags::None;

	if (Method != EIoEncryptionMethod::None)
	{
		Settings.ContainerFlags |= EIoContainerFlags::Encrypted;
		Settings.EncryptionKeyGuid = TestKeyGuid;
		Settings.EncryptionKey = Key;
	}

	Settings.EncryptionMethod = Method;

	return Settings;
}

static FString MakeTempTocPath()
{
	return FPaths::CreateTempFilename(FPlatformProcess::UserTempDir(), TEXT("IoStoreTocTest"), TEXT(".utoc"));
}

static TArray<uint8> LoadFile(const FString& Path)
{
	TArray<uint8> Bytes;

	FFileHelper::LoadFileToArray(Bytes, *Path);

	return Bytes;
}

static bool ContainsBytes(TConstArrayView<uint8> Haystack, TConstArrayView<uint8> Needle)
{
	if (Needle.IsEmpty() || Needle.Num() > Haystack.Num())
	{
		return false;
	}

	for (int32 Start=0; Start + Needle.Num() <= Haystack.Num(); ++Start)
	{
		if (FMemory::Memcmp(Haystack.GetData() + Start, Needle.GetData(), Needle.Num()) == 0)
		{
			return true;
		}
	}

	return false;
}

template <typename T>
static TConstArrayView<uint8> AsBytes(const TArray<T>& Array)
{
	return TConstArrayView<uint8>(reinterpret_cast<const uint8*>(Array.GetData()), int32(Array.NumBytes()));
}

static bool IsZeroIV(const FIoStoreEncryptionIV& IV)
{
	for (uint8 Byte : IV.Bytes)
	{
		if (Byte != 0)
		{
			return false;
		}
	}

	return true;
}

template <typename T>
static bool SameBytes(TConstArrayView<T> A, const TArray<T>& B)
{
	return A.Num() == B.Num() && (A.Num() == 0 || FMemory::Memcmp(A.GetData(), B.GetData(), B.NumBytes()) == 0);
}

static TArray<FString> ReadFileNames(TConstArrayView<uint8> DirectoryIndex, int32 EntryCount)
{
	TArray<FString> Names;

	Names.SetNum(EntryCount);

	FIoDirectoryIndexReader Reader;

	if (!Reader.Initialize(DirectoryIndex, FAES::FAESKey()).IsOk())
	{
		return {};
	}

	Reader.IterateDirectoryIndex(FIoDirectoryIndexHandle::RootDirectory(), TEXT(""),
		[&Names](FStringView FileName, uint32 UserData) -> bool
		{
			if (Names.IsValidIndex(int32(UserData)))
			{
				Names[int32(UserData)] = FString(FileName);
			}

			return true;
		});

	return Names;
}

/** Writes a TOC in the layout used before EIoStoreTocVersion::EncryptedTocSections (dir index its own encryption unit). */
static bool WriteLegacyToc(const FString& Path, const FTestToc& InToc, EIoEncryptionMethod Method, const FAES::FAESKey& Key)
{
	TArray<FIoStoreEncryptionIV> IVs = InToc.BlockIVs;

	// Re-generate an encrypted directory index the old way
	FIoDirectoryIndexWriter Writer;

	Writer.SetMountPoint(TEXT("../../../TestPlugin/"));

	for (int32 Index = 0; Index < InToc.FileNames.Num(); ++Index)
	{
		Writer.SetFileUserData(Writer.AddFile(InToc.FileNames[Index]), Index);
	}

	TArray<uint8> DirectoryIndex;
	FIoStoreEncryptionIV DirectoryIndexIV;

	const bool bHasStoredIVs = EncryptionMethodNeedsStoredIVs(Method);

	Writer.Flush(DirectoryIndex, Key, Method, bHasStoredIVs ? &DirectoryIndexIV : nullptr);

	if (bHasStoredIVs)
	{
		IVs.Add(DirectoryIndexIV);
	}

	FIoStoreTocHeader Header;

	FMemory::Memzero(&Header, sizeof(Header));

	Header.MakeMagic();
	Header.Version = static_cast<uint8>(EIoStoreTocVersion::TocPatchFlags);
	Header.TocHeaderSize = sizeof(FIoStoreTocHeader);
	Header.TocEntryCount = InToc.ChunkIds.Num();
	Header.TocCompressedBlockEntryCount = InToc.CompressionBlocks.Num();
	Header.TocCompressedBlockEntrySize = sizeof(FIoStoreTocCompressedBlockEntry);
	Header.CompressionMethodNameLength = FIoStoreTocResource::CompressionMethodNameLen;
	Header.CompressionBlockSize = TestCompressionBlockSize;
	Header.DirectoryIndexSize = DirectoryIndex.Num();
	Header.PartitionCount = 1;
	Header.PartitionSize = MAX_uint64;
	Header.ContainerId = FIoContainerId::FromName(TEXT("IoStoreTocTest"));
	Header.EncryptionKeyGuid = TestKeyGuid;
	Header.ContainerFlags = EIoContainerFlags::Indexed | EIoContainerFlags::Encrypted;
	Header.EncryptionMethod = Method;
	Header.TocSourceHashCount = InToc.SourceHashes.Num();
	Header.EncryptionIVCount = IVs.Num();

	TArray<uint8> Bytes;

	Bytes.Append(reinterpret_cast<const uint8*>(&Header), sizeof(Header));
	Bytes.Append(AsBytes(InToc.ChunkIds));
	Bytes.Append(AsBytes(InToc.ChunkOffsetLengths));
	Bytes.Append(AsBytes(InToc.CompressionBlocks));
	Bytes.Append(AsBytes(IVs));
	Bytes.Append(DirectoryIndex);
	Bytes.Append(AsBytes(InToc.ChunkMetas));
	Bytes.Append(AsBytes(InToc.SourceHashes));

	return FFileHelper::SaveArrayToFile(Bytes, *Path);
}

TEST_CASE("Core::IO::IoStoreToc::Header", "[Core][IO][IoStoreToc]")
{
	STATIC_CHECK(sizeof(FIoStoreTocHeader) == 144);
	STATIC_CHECK(sizeof(FIoChunkId) == 12);
	STATIC_CHECK(sizeof(FIoStoreTocEntryMeta) == 24);
	STATIC_CHECK(sizeof(FIoStoreTocSourceHashEntry) == 32);
}

TEST_CASE("Core::IO::IoStoreToc::RoundTrip", "[Core][IO][IoStoreToc]")
{
	const EIoEncryptionMethod Method = GENERATE(EIoEncryptionMethod::None, EIoEncryptionMethod::AES, EIoEncryptionMethod::AES_CTR);
	const bool bIndexed = GENERATE(false, true);
	const bool bWithSourceHashes = GENERATE(false, true);
	const int32 EntryCount = GENERATE(1, 2, 3, 4, 13);	// Covers every chunk ID / meta padding size

	const bool bEncrypted = Method != EIoEncryptionMethod::None;
	const bool bEncryptedSections = !EncryptionMethodExcludesStoredIVs(Method);
	const bool bNeedsKey = bEncryptedSections || (bEncrypted && bIndexed);
	const FAES::FAESKey Key = MakeKey(1);
	const FTestToc Expected = BuildTestToc(EntryCount, bIndexed, bWithSourceHashes, EncryptionMethodNeedsStoredIVs(Method));

	const FString Path = MakeTempTocPath();

	ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path); };

	FIoStoreTocResource Resource = MakeResource(Expected);
	TIoStatusOr<uint64> WriteResult = FIoStoreTocResource::Write(*Path, Resource, TestCompressionBlockSize, 0, MakeSettings(Method, bIndexed, Key));

	REQUIRE(WriteResult.IsOk());

	// The source resource must stay usable as plaintext after writing
	CHECK(Algo::Compare(Resource.ChunkIds, Expected.ChunkIds));

	SECTION("Header")
	{
		const FIoStoreTocHeader& Header = Resource.Header;

		CHECK(Header.Version == static_cast<uint8>(EIoStoreTocVersion::Latest));
		CHECK(Header.HasEncryptedTocSections() == bEncryptedSections);
		CHECK(Header.EncryptionIVCount == uint32(Expected.BlockIVs.Num()));	// No extra directory index IV

		// On-disk section sizes, padded to the AES block size when encrypted
		const uint64 ChunkIdsPlainSize = Expected.ChunkIds.NumBytes();
		const uint64 ChunkMetaDataPlainSize = Expected.ChunkMetas.NumBytes();
		const uint64 SourceHashesPlainSize = Expected.SourceHashes.NumBytes();

		CHECK(Header.ChunkIdsSize == (bEncryptedSections ? Align(ChunkIdsPlainSize, FAES::AESBlockSize) : ChunkIdsPlainSize));
		CHECK(Header.ChunkMetaDataSize == (bEncryptedSections ? Align(ChunkMetaDataPlainSize, FAES::AESBlockSize) : ChunkMetaDataPlainSize));
		CHECK(Header.SourceHashesSize == (bEncryptedSections ? Align(SourceHashesPlainSize, FAES::AESBlockSize) : SourceHashesPlainSize));

		// TOC section IVs follow the block IVs, for methods that store IVs
		const uint32 ExpectedTocSectionIVCount = EncryptionMethodNeedsStoredIVs(Method) ? FIoStoreTocHeader::EncryptedTocSectionIVCount : 0;

		CHECK(Header.GetTocSectionIVCount() == ExpectedTocSectionIVCount);

		FIoStoreTocResourceView View;
		FIoStoreTocResourceStorage Storage;

		REQUIRE(FIoStoreTocResourceView::Read(*Path, EIoStoreTocReadOptions::Default, View, Storage).IsOk());
		REQUIRE(uint32(View.TocSectionIVs.Num()) == ExpectedTocSectionIVCount);
		CHECK(SameBytes(View.EncryptionIVs, Expected.BlockIVs));

		for (const FIoStoreEncryptionIV& IV : View.TocSectionIVs)
		{
			CHECK_FALSE(IsZeroIV(IV));
		}
	}

	SECTION("Section sizes are validated against the entry counts")
	{
		TArray<uint8> FileBytes = LoadFile(Path);

		REQUIRE(FileBytes.Num() >= int32(sizeof(FIoStoreTocHeader)));

		// Grow ChunkIdsSize by one AES block, which no valid TOC can have
		FIoStoreTocHeader Header;

		FMemory::Memcpy(&Header, FileBytes.GetData(), sizeof(Header));

		Header.ChunkIdsSize += FAES::AESBlockSize;

		FMemory::Memcpy(FileBytes.GetData(), &Header, sizeof(Header));

		const FString CorruptPath = MakeTempTocPath();

		ON_SCOPE_EXIT { IFileManager::Get().Delete(*CorruptPath); };

		REQUIRE(FFileHelper::SaveArrayToFile(FileBytes, *CorruptPath));

		FIoStoreTocResourceView View;
		FIoStoreTocResourceStorage Storage;

		CHECK(FIoStoreTocResourceView::Read(*CorruptPath, EIoStoreTocReadOptions::ReadAll, View, Storage).GetErrorCode() == EIoErrorCode::CorruptToc);
	}

	SECTION("Sections on disk")
	{
		const TArray<uint8> FileBytes = LoadFile(Path);

		REQUIRE(FileBytes.Num() > 0);

		CHECK(ContainsBytes(FileBytes, AsBytes(Expected.ChunkIds)) == !bEncryptedSections);
		CHECK(ContainsBytes(FileBytes, AsBytes(Expected.ChunkMetas)) == !bEncryptedSections);

		if (!Expected.SourceHashes.IsEmpty())
		{
			CHECK(ContainsBytes(FileBytes, AsBytes(Expected.SourceHashes)) == !bEncryptedSections);
		}

		if (bIndexed)
		{
			CHECK(ContainsBytes(FileBytes, Expected.DirectoryIndex) == !bEncrypted);
		}

		// Offsets and compression blocks stay plaintext
		CHECK(ContainsBytes(FileBytes, AsBytes(Expected.ChunkOffsetLengths)));
		CHECK(ContainsBytes(FileBytes, AsBytes(Expected.CompressionBlocks)));
	}

	SECTION("ReadAll + DecryptSections")
	{
		FIoStoreTocResourceView View;
		FIoStoreTocResourceStorage Storage;

		REQUIRE(FIoStoreTocResourceView::Read(*Path, EIoStoreTocReadOptions::ReadAll, View, Storage).IsOk());

		CHECK(View.ChunkIds.IsEmpty() == bEncryptedSections);
		CHECK(View.EncryptedChunkIds.IsEmpty() == !bEncryptedSections);

		REQUIRE(View.DecryptSections(Key, Storage).IsOk());

		CHECK(SameBytes(View.ChunkIds, Expected.ChunkIds));
		CHECK(SameBytes(View.ChunkOffsetLengths, Expected.ChunkOffsetLengths));
		CHECK(SameBytes(View.CompressionBlocks, Expected.CompressionBlocks));
		CHECK(SameBytes(View.EncryptionIVs, Expected.BlockIVs));
		CHECK(SameBytes(View.ChunkMetas, Expected.ChunkMetas));
		CHECK(SameBytes(View.SourceHashes, Expected.SourceHashes));

		if (bIndexed)
		{
			// Padded with its own leading bytes when encrypted
			REQUIRE(View.DirectoryIndexBuffer.Num() >= Expected.DirectoryIndex.Num());
			CHECK(FMemory::Memcmp(View.DirectoryIndexBuffer.GetData(), Expected.DirectoryIndex.GetData(), Expected.DirectoryIndex.Num()) == 0);
			CHECK(Algo::Compare(ReadFileNames(View.DirectoryIndexBuffer, EntryCount), Expected.FileNames));
		}
		else
		{
			CHECK(View.DirectoryIndexBuffer.IsEmpty());
		}
	}

	SECTION("Default read skips the directory index and meta data")
	{
		FIoStoreTocResourceView View;
		FIoStoreTocResourceStorage Storage;

		REQUIRE(FIoStoreTocResourceView::Read(*Path, EIoStoreTocReadOptions::Default, View, Storage).IsOk());

		CHECK(View.EncryptedDirectoryIndex.IsEmpty());
		CHECK(View.EncryptedToolingSections.IsEmpty());
		CHECK(View.DirectoryIndexBuffer.IsEmpty());
		CHECK(View.ChunkMetas.IsEmpty());

		// Sections after the skipped directory index are still read from the right place
		CHECK(SameBytes(View.ChunkOffsetLengths, Expected.ChunkOffsetLengths));
		CHECK(SameBytes(View.CompressionBlocks, Expected.CompressionBlocks));

		REQUIRE(View.DecryptSections(Key, Storage).IsOk());
		CHECK(SameBytes(View.ChunkIds, Expected.ChunkIds));
	}

	SECTION("Partial decrypt matches decrypting the whole runtime block")
	{
		if (bEncryptedSections && bIndexed)
		{
			FIoStoreTocResourceView View;
			FIoStoreTocResourceStorage Storage;

			REQUIRE(FIoStoreTocResourceView::Read(*Path, EIoStoreTocReadOptions::ReadDirectoryIndex, View, Storage).IsOk());

			const int32 ChunkIdsSize = int32(View.Header.ChunkIdsSize);

			// Decrypt the whole runtime block in one go, from the start of its unit
			TArray<uint8> RuntimeBlock(View.EncryptedChunkIds);

			RuntimeBlock.Append(View.EncryptedDirectoryIndex);

			REQUIRE(View.TocSectionIVs.Num() == int32(FIoStoreTocHeader::EncryptedTocSectionIVCount));
			uint8 CounterBlock[FIoStoreEncryptionIV::CounterBlockSizeInBytes];

			View.TocSectionIVs[FIoStoreTocHeader::RuntimeBlockIVIdx].ToCounterBlock(CounterBlock);

			UE::Crypto::FAES_CTR::Decrypt(TArrayView64<uint8>(RuntimeBlock.GetData(), RuntimeBlock.Num()), Key,
				TConstArrayView64<uint8>(CounterBlock, UE_ARRAY_COUNT(CounterBlock)));

			// DecryptSections decrypts the chunk IDs and the directory index separately
			REQUIRE(View.DecryptSections(Key, Storage).IsOk());

			CHECK(FMemory::Memcmp(RuntimeBlock.GetData(), View.ChunkIds.GetData(), View.ChunkIds.NumBytes()) == 0);
			CHECK(FMemory::Memcmp(RuntimeBlock.GetData() + ChunkIdsSize, View.DirectoryIndexBuffer.GetData(), View.DirectoryIndexBuffer.Num()) == 0);
		}
	}

	SECTION("Keys")
	{
		if (bEncrypted)
		{
			FIoStoreTocResourceView View;
			FIoStoreTocResourceStorage Storage;

			REQUIRE(FIoStoreTocResourceView::Read(*Path, EIoStoreTocReadOptions::ReadAll, View, Storage).IsOk());
			CHECK(View.DecryptSections(FAES::FAESKey(), Storage).GetErrorCode() == EIoErrorCode::InvalidEncryptionKey);

			// Unauthenticated: a wrong key decrypts, to garbage
			FIoStoreTocResourceView WrongKeyView = View;

			REQUIRE(WrongKeyView.DecryptSections(MakeKey(2), Storage).IsOk());

			if (bEncryptedSections)
			{
				CHECK_FALSE(SameBytes(WrongKeyView.ChunkIds, Expected.ChunkIds));
			}
			else if (bIndexed)
			{
				REQUIRE(WrongKeyView.DirectoryIndexBuffer.Num() >= Expected.DirectoryIndex.Num());
				CHECK(FMemory::Memcmp(WrongKeyView.DirectoryIndexBuffer.GetData(), Expected.DirectoryIndex.GetData(), Expected.DirectoryIndex.Num()) != 0);
			}
		}
		else
		{
			FIoStoreTocResourceView View;
			FIoStoreTocResourceStorage Storage;

			REQUIRE(FIoStoreTocResourceView::Read(*Path, EIoStoreTocReadOptions::ReadAll, View, Storage).IsOk());
			CHECK(View.DecryptSections(FAES::FAESKey(), Storage).IsOk());
			CHECK(SameBytes(View.ChunkIds, Expected.ChunkIds));
		}
	}

	SECTION("IIoStoreTocReader")
	{
		TMap<FGuid, FAES::FAESKey> Keys;

		Keys.Add(TestKeyGuid, Key);

		TIoStatusOr<TUniquePtr<IIoStoreTocReader>> Reader = IIoStoreTocReader::ReadFromDisk(*Path, Keys);

		REQUIRE(Reader.IsOk());

		const TUniquePtr<IIoStoreTocReader>& TocReader = Reader.ValueOrDie();

		for (int32 Idx=0; Idx<EntryCount; ++Idx)
		{
			const FIoStoreTocChunkInfo Info = TocReader->GetTocChunkInfo(Idx);
			CHECK(Info.Id == Expected.ChunkIds[Idx]);
			if (bIndexed)
			{
				CHECK(Info.FileName == Expected.FileNames[Idx]);
			}
		}

		if (bEncrypted)
		{
			CHECK_FALSE(IIoStoreTocReader::ReadFromDisk(*Path, TMap<FGuid, FAES::FAESKey>()).IsOk());
		}
	}

	SECTION("Pass-through without key is byte identical")
	{
		if (bEncrypted)
		{
			FIoStoreTocResource ReadBack;

			REQUIRE(FIoStoreTocResource::Read(*Path, EIoStoreTocReadOptions::ReadAll, ReadBack).IsOk());

			// Same settings as e.g. SignIoStoreContainer, without the encryption key
			FIoContainerSettings Settings = MakeSettings(Method, bIndexed, FAES::FAESKey());

			Settings.ContainerId = ReadBack.Header.ContainerId;

			const FString CopyPath = MakeTempTocPath();

			ON_SCOPE_EXIT { IFileManager::Get().Delete(*CopyPath); };

			REQUIRE(FIoStoreTocResource::Write(*CopyPath, ReadBack, TestCompressionBlockSize, 0, Settings).IsOk());
			CHECK(LoadFile(CopyPath) == LoadFile(Path));
		}
	}

	SECTION("Changes after DecryptSections are written")
	{
		if (bEncrypted)
		{
			FIoStoreTocResource ReadBack;

			REQUIRE(FIoStoreTocResource::Read(*Path, EIoStoreTocReadOptions::ReadAll, ReadBack).IsOk());
			REQUIRE(ReadBack.DecryptSections(Key).IsOk());

			// Same entry count, so only the plaintext differs from the retained ciphertext
			const FIoChunkId ChangedChunkId = CreateIoChunkId(0xFEEDF00Dull, 0, EIoChunkType::ExportBundleData);
			const int32 ChangedValue = 0x1234;
			const FIoHash ChangedChunkHash = FIoHash::HashBuffer(&ChangedValue, sizeof(ChangedValue));

			ReadBack.ChunkIds[0] = ChangedChunkId;
			ReadBack.ChunkMetas[0].IoChunkHash = ChangedChunkHash;

			const FString ChangedPath = MakeTempTocPath();

			ON_SCOPE_EXIT { IFileManager::Get().Delete(*ChangedPath); };

			// Decrypted sections are always re-encrypted, which needs the key
			FIoStoreTocResource ReadBackNoKey = ReadBack;

			CHECK(FIoStoreTocResource::Write(*ChangedPath, ReadBackNoKey, TestCompressionBlockSize, 0, MakeSettings(Method, bIndexed, FAES::FAESKey())).IsOk() == !bNeedsKey);

			REQUIRE(FIoStoreTocResource::Write(*ChangedPath, ReadBack, TestCompressionBlockSize, 0, MakeSettings(Method, bIndexed, Key)).IsOk());

			FIoStoreTocResourceView View;
			FIoStoreTocResourceStorage Storage;

			REQUIRE(FIoStoreTocResourceView::Read(*ChangedPath, EIoStoreTocReadOptions::ReadAll, View, Storage).IsOk());
			REQUIRE(View.DecryptSections(Key, Storage).IsOk());

			CHECK(View.ChunkIds[0] == ChangedChunkId);
			CHECK(View.ChunkMetas[0].IoChunkHash == ChangedChunkHash);

			// Everything else is unchanged
			for (int32 Idx=1; Idx<EntryCount; ++Idx)
			{
				CHECK(View.ChunkIds[Idx] == Expected.ChunkIds[Idx]);
			}

			if (bIndexed)
			{
				CHECK(Algo::Compare(ReadFileNames(View.DirectoryIndexBuffer, EntryCount), Expected.FileNames));
			}
		}
	}

	SECTION("Plaintext write without key fails when the TOC has encrypted data")
	{
		if (bEncrypted)
		{
			FIoStoreTocResource Plain = MakeResource(Expected);
			const FString OtherPath = MakeTempTocPath();

			ON_SCOPE_EXIT { IFileManager::Get().Delete(*OtherPath); };

			CHECK(FIoStoreTocResource::Write(*OtherPath, Plain, TestCompressionBlockSize, 0, MakeSettings(Method, bIndexed, FAES::FAESKey())).IsOk() == !bNeedsKey);
		}
	}

	SECTION("Deterministic")
	{
		FIoStoreTocResource Again = MakeResource(Expected);
		const FString AgainPath = MakeTempTocPath();

		ON_SCOPE_EXIT { IFileManager::Get().Delete(*AgainPath); };

		REQUIRE(FIoStoreTocResource::Write(*AgainPath, Again, TestCompressionBlockSize, 0, MakeSettings(Method, bIndexed, Key)).IsOk());
		CHECK(LoadFile(AgainPath) == LoadFile(Path));
	}
}

TEST_CASE("Core::IO::IoStoreToc::LegacyVersion", "[Core][IO][IoStoreToc]")
{
	const EIoEncryptionMethod Method = GENERATE(EIoEncryptionMethod::AES, EIoEncryptionMethod::AES_CTR);
	constexpr int32 EntryCount = 7;

	const bool bEncryptedSections = !EncryptionMethodExcludesStoredIVs(Method);
	const FAES::FAESKey Key = MakeKey(3);
	const FTestToc Expected = BuildTestToc(EntryCount, /*bIndexed*/ true, /*bWithSourceHashes*/ true, EncryptionMethodNeedsStoredIVs(Method));

	const FString Path = MakeTempTocPath();

	ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path); };

	REQUIRE(WriteLegacyToc(Path, Expected, Method, Key));

	SECTION("Reads, directory index decrypts")
	{
		FIoStoreTocResourceView View;
		FIoStoreTocResourceStorage Storage;

		REQUIRE(FIoStoreTocResourceView::Read(*Path, EIoStoreTocReadOptions::ReadAll, View, Storage).IsOk());

		CHECK_FALSE(View.Header.HasEncryptedTocSections());
		CHECK(SameBytes(View.ChunkIds, Expected.ChunkIds));
		CHECK(SameBytes(View.ChunkMetas, Expected.ChunkMetas));
		CHECK(SameBytes(View.SourceHashes, Expected.SourceHashes));

		REQUIRE(View.DecryptSections(Key, Storage).IsOk());
		CHECK(Algo::Compare(ReadFileNames(View.DirectoryIndexBuffer, EntryCount), Expected.FileNames));
	}

	SECTION("Rewrite needs the key")
	{
		FIoStoreTocResource Resource;

		REQUIRE(FIoStoreTocResource::Read(*Path, EIoStoreTocReadOptions::ReadAll, Resource).IsOk());

		const FString NewPath = MakeTempTocPath();

		ON_SCOPE_EXIT { IFileManager::Get().Delete(*NewPath); };

		// Old encrypted directory index can only be passed through when its layout is unchanged
		FIoStoreTocResource NotDecrypted = Resource;

		CHECK(FIoStoreTocResource::Write(*NewPath, NotDecrypted, TestCompressionBlockSize, 0, MakeSettings(Method, true, Key)).IsOk() == !bEncryptedSections);

		// Upgrades to the new format once decrypted
		REQUIRE(Resource.DecryptSections(Key).IsOk());
		REQUIRE(FIoStoreTocResource::Write(*NewPath, Resource, TestCompressionBlockSize, 0, MakeSettings(Method, true, Key)).IsOk());
		CHECK(Resource.Header.HasEncryptedTocSections() == bEncryptedSections);
		CHECK(Resource.Header.EncryptionIVCount == uint32(Expected.BlockIVs.Num()));

		TMap<FGuid, FAES::FAESKey> Keys;
		Keys.Add(TestKeyGuid, Key);
		TIoStatusOr<TUniquePtr<IIoStoreTocReader>> Reader = IIoStoreTocReader::ReadFromDisk(*NewPath, Keys);

		REQUIRE(Reader.IsOk());

		for (int32 Idx=0; Idx<EntryCount; ++Idx)
		{
			const FIoStoreTocChunkInfo Info = Reader.ValueOrDie()->GetTocChunkInfo(Idx);

			CHECK(Info.Id == Expected.ChunkIds[Idx]);
			CHECK(Info.FileName == Expected.FileNames[Idx]);
		}
	}
}

} // namespace UE::IO::IoStoreTocTest

#endif // WITH_LOW_LEVEL_TESTS
