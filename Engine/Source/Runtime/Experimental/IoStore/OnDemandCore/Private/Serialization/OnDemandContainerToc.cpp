// Copyright Epic Games, Inc. All Rights Reserved.

#include "IO/Serialization/OnDemandContainerToc.h"

#include "Algo/Find.h"
#include "Async/MappedFileHandle.h"
#include "Containers/ArrayView.h"
#include "Containers/ChunkedArray.h"
#include "Containers/Utf8String.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "HAL/Platform.h"
#include "HAL/PlatformFileManager.h"
#include "IO/IoStatus.h"
#include "IO/OnDemandToc.h"
#include "Memory/MemoryView.h"
#include "Misc/DateTime.h"
#include "Serialization/Archive.h"
#include "Serialization/LargeMemoryWriter.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

#ifndef WITH_IOSTORE_ONDEMAND_TESTS
#define WITH_IOSTORE_ONDEMAND_TESTS 0
#endif

#if WITH_IOSTORE_ONDEMAND_TESTS
#include "TestHarness.h"
#include "TestMacros/Assertions.h"
#include <catch2/generators/catch_generators.hpp>
#include "IO/IoChunkId.h"
#include "IO/PackageId.h"
#endif

namespace UE::IoStore::Serialization
{

////////////////////////////////////////////////////////////////////////////////
FOnDemandTocStorage::FOnDemandTocStorage()
{
}

FOnDemandTocStorage::FOnDemandTocStorage(
	FIoBuffer InHeaderData,
	FIoBuffer InContainerData)
		: HeaderData(InHeaderData)
{
	ContainerData.Emplace<FMemoryStorage>(FMemoryStorage{ .Buffer = InContainerData });
}

FOnDemandTocStorage::FOnDemandTocStorage(
	FIoBuffer InHeaderData,
	TUniquePtr<IMappedFileHandle>&& File,
	TUniquePtr<IMappedFileRegion>&& Region)
		: HeaderData(InHeaderData)
{
	ContainerData.Emplace<FMappedFileStorage>(FMappedFileStorage
	{
		.MappedFile		= MoveTemp(File),
		.MappedRegion	= MoveTemp(Region)
	});
}

FOnDemandTocStorage::FOnDemandTocStorage(FOnDemandTocStorage&& Other)
	: HeaderData(MoveTemp(Other.HeaderData))
	, ContainerData(MoveTemp(Other.ContainerData))
{
}

FOnDemandTocStorage::~FOnDemandTocStorage()
{
}

FOnDemandTocStorage& FOnDemandTocStorage::operator=(FOnDemandTocStorage&& Other)
{
	HeaderData = MoveTemp(Other.HeaderData);
	ContainerData = MoveTemp(Other.ContainerData);
	return *this;
}

FMemoryView FOnDemandTocStorage::GetView() const
{
	if (const FMemoryStorage* MemoryStorage = ContainerData.TryGet<FMemoryStorage>())
	{
		return MemoryStorage->Buffer.GetView();
	}
	else if (const FMappedFileStorage* FileStorage = ContainerData.TryGet<FMappedFileStorage>())
	{
		return MakeMemoryView(FileStorage->MappedRegion->GetMappedPtr(), FileStorage->MappedRegion->GetMappedSize());
	}

	return FMemoryView();
}

FOnDemandTocStorageType FOnDemandTocStorage::StorageType() const
{
	if (ContainerData.IsType<FMappedFileStorage>())
	{
		return FOnDemandTocStorageType::MemoryMapped;
	}
	else if (ContainerData.IsType<FMemoryStorage>())
	{
		return FOnDemandTocStorageType::Memory;
	}

	return FOnDemandTocStorageType::Invalid;
}

////////////////////////////////////////////////////////////////////////////////
class FOnDemandTocWriter::FImpl
{
	using FOnDemandStringEntry = V1::FOnDemandStringEntry;

public:
	TIoStatusOr<uint64> Write(const UE::IoStore::FOnDemandToc& Toc, FArchive& Ar)
	{
		using namespace UE::IoStore::Serialization::V1;

		TArray<FOnDemandContainerEntry> ContainerEntries;
		FLargeMemoryWriter				ContainerDataAr;
		const int64						ArStart = Ar.Tell();

		for (int32 ContainerIndex = 0; const UE::IoStore::FOnDemandTocContainerEntry& LegacyContainer : Toc.Containers)
		{
			TConstArrayView<uint32>			LegacyContainerBlockSizes = LegacyContainer.BlockSizes;
			TConstArrayView<FIoBlockHash>	LegacyContainerBlockHashes = LegacyContainer.BlockHashes;
			TArray<FIoChunkId>				ChunkIds;
			TArray<FOnDemandChunkEntry>		ChunkEntries;
			TArray<uint32>					BlockSizes;
			TArray<FIoBlockHash>			BlockHashes;
			TArray<FOnDemandTagSetEntry>	TagSets;
			TArray<uint32>					TagSetIndices;

			TArray<int32> EntryIndices;
			EntryIndices.Reserve(LegacyContainer.Entries.Num());
			for (int32 Idx = 0; Idx < LegacyContainer.Entries.Num(); ++Idx)
			{
				EntryIndices.Add(Idx);
			}

			EntryIndices.Sort([&LegacyContainer](int32 LHS, int32 RHS)
			{
				return LegacyContainer.Entries[LHS].ChunkId < LegacyContainer.Entries[RHS].ChunkId;
			});

			for (int32 EntryIndex : EntryIndices)
			{
				const FOnDemandTocEntry&		LegacyEntry = LegacyContainer.Entries[EntryIndex];
				TConstArrayView<uint32>			LegacyBlockSizes = LegacyContainerBlockSizes.Mid(LegacyEntry.BlockOffset, LegacyEntry.BlockCount);
				TConstArrayView<FIoBlockHash>	LegacyBlockHashes = LegacyContainerBlockHashes.Mid(LegacyEntry.BlockOffset, LegacyEntry.BlockCount);

				ChunkIds.Add(LegacyEntry.ChunkId);

				FOnDemandChunkBlockInfo ChunkBlockInfo =
					FOnDemandChunkBlockInfo::FromOffsetAndCount(uint32(BlockSizes.Num()), LegacyEntry.BlockCount);

				// If the chunk only has a single compression block, the size and block hash are encoded into the chunk entry
				if (LegacyBlockSizes.Num() > 1)
				{
					BlockSizes.Append(LegacyBlockSizes);
					BlockHashes.Append(LegacyBlockHashes);
				}
				else
				{
					check(!LegacyBlockSizes.IsEmpty() && !LegacyBlockHashes.IsEmpty());
					ChunkBlockInfo = FOnDemandChunkBlockInfo::FromSizeAndHash(LegacyBlockSizes[0], LegacyBlockHashes[0]);
				}

				ChunkEntries.Add(FOnDemandChunkEntry
				{
					.Hash			= LegacyEntry.Hash,
					.RawSize		= IntCastChecked<uint32>(LegacyEntry.RawSize),
					.EncodedSize	= IntCastChecked<uint32>(LegacyEntry.EncodedSize),
					.BlockInfo		= ChunkBlockInfo
				});
			}

			for (const FOnDemandTocTagSet& LegacyTagSet : Toc.TagSets)
			{
				for (const FOnDemandTocTagSetPackageList& PkgList : LegacyTagSet.Packages)
				{
					if (PkgList.ContainerIndex == ContainerIndex)
					{
						FOnDemandTagSetEntry& TagSetEntry	= TagSets.AddDefaulted_GetRef();
						TagSetEntry.Tag						= WriteString(LegacyTagSet.Tag);
						TagSetEntry.Offset					= TagSetIndices.Num();
						TagSetEntry.Count					= PkgList.PackageIndicies.Num();

						TagSetIndices.Append(PkgList.PackageIndicies);
					}
				}
			}

			FOnDemandContainerEntry& ContainerEntry = ContainerEntries.AddDefaulted_GetRef();
			ContainerEntry.ContainerId			= LegacyContainer.ContainerId;
			ContainerEntry.ContainerName		= WriteString(LegacyContainer.ContainerName);
			ContainerEntry.ContainerHeaderSize	= LegacyContainer.Header.Num();
			ContainerEntry.ChunkCount			= LegacyContainer.Entries.Num();
			ContainerEntry.BlockCount			= BlockSizes.Num();
			ContainerEntry.BlockSize			= Toc.Header.BlockSize;
			ContainerEntry.TagSetCount			= TagSets.Num();
			ContainerEntry.TagSetIndicesCount	= TagSetIndices.Num();
			ContainerEntry.UTocHash				= LegacyContainer.UTocHash;
			ContainerEntry.ContainerFlags		= Toc.Header.Flags;
			ContainerEntry.FileContainerFlags 	= LegacyContainer.ContainerFlags;

			if (LegacyContainer.EncryptionKeyGuid.IsEmpty() == false)
			{
				ensure(FGuid::Parse(LegacyContainer.EncryptionKeyGuid, ContainerEntry.EncryptionKeyGuid));
			}

			ContainerEntry.DataOffset = IntCastChecked<uint32>(ContainerDataAr.Tell());
			{
				ContainerDataAr.Serialize(ChunkIds.GetData(), ChunkIds.GetTypeSize() * ChunkIds.Num());
				ContainerDataAr.Serialize(ChunkEntries.GetData(), ChunkEntries.GetTypeSize() * ChunkEntries.Num());
				ContainerDataAr.Serialize((void*)BlockSizes.GetData(), BlockSizes.GetTypeSize() * BlockSizes.Num());
				ContainerDataAr.Serialize((void*)BlockHashes.GetData(), BlockHashes.GetTypeSize() * BlockHashes.Num());
				ContainerDataAr.Serialize(TagSets.GetData(), TagSets.GetTypeSize() * TagSets.Num());
				ContainerDataAr.Serialize(TagSetIndices.GetData(), TagSetIndices.GetTypeSize() * TagSetIndices.Num());
				ContainerDataAr.Serialize((void*)LegacyContainer.Header.GetData(), LegacyContainer.Header.Num());
			}
			ContainerEntry.DataSize = IntCastChecked<uint32>(ContainerDataAr.Tell()) - ContainerEntry.DataOffset;

			ContainerIndex++;
		}

		V1::FOnDemandTocHeader Header;
		Header.EpochTimestamp		= FDateTime::Now().ToUnixTimestamp();
		Header.BuildVersion			= WriteString(Toc.Meta.BuildVersion);
		Header.TargetPlatform		= WriteString(Toc.Meta.TargetPlatform);
		Header.ChunksDirectory		= WriteString(Toc.Header.ChunksDirectory);
		Header.HostGroupName		= WriteString(Toc.Header.HostGroupName);
		Header.CompressionFormat	= WriteString(Toc.Header.CompressionFormat);
		Header.ContainerCount		= Toc.Containers.Num();
		Header.StringTableLen		= StringTableLen;

		Ar.Serialize(&Header, sizeof(FOnDemandTocHeader));
		{
			const int64 StringTableOffset = Ar.Tell();
			for (const FUtf8String& String : StringTable)
			{
				Ar.Serialize((void*)*String, sizeof(UTF8CHAR) * String.Len());
			}
			const int64 StringTableSize = Ar.Tell() - StringTableOffset;

			if (sizeof(UTF8CHAR) * Header.StringTableLen != StringTableSize)
			{
				return FIoStatus(EIoErrorCode::WriteError, TEXT("Unexpected string table size"));
			}
		}
		Ar.Serialize((void*)ContainerEntries.GetData(), ContainerEntries.GetTypeSize() * ContainerEntries.Num());
		Ar.Serialize(ContainerDataAr.GetData(), ContainerDataAr.TotalSize());

		FOnDemandTocFooter Footer;
		Ar.Serialize(&Footer, sizeof(FOnDemandTocFooter));

		return uint64(Ar.Tell() - ArStart);
	}

private:
	FOnDemandStringEntry WriteString(const FStringView& String)
	{
		if (String.IsEmpty())
		{
			return FOnDemandStringEntry{};
		}

		FUtf8String Utf8String(String);
		if (const FOnDemandStringEntry* ExistingEntry = StringToEntry.Find(Utf8String))
		{
			return *ExistingEntry;
		}
		else
		{
			const FOnDemandStringEntry NewEntry = FOnDemandStringEntry
			{
				.Offset = uint32(StringTableLen),
				.Len	= uint32(Utf8String.Len())
			};

			StringTableLen += Utf8String.Len();
			const int32 Index = StringTable.AddElement(MoveTemp(Utf8String));
			StringToEntry.Add(StringTable[Index], NewEntry);

			return NewEntry;
		}
	}

	using FLookup = TMap<FUtf8StringView, FOnDemandStringEntry>;

	FLookup						StringToEntry;
	TChunkedArray<FUtf8String>	StringTable;
	int32						StringTableLen = 0;
};

////////////////////////////////////////////////////////////////////////////////
FOnDemandTocWriter::FOnDemandTocWriter()
	: Impl(MakeUnique<FImpl>())
{
}

FOnDemandTocWriter::FOnDemandTocWriter(FOnDemandTocWriter&& Other)
	: Impl(MoveTemp(Other.Impl))
{
}

FOnDemandTocWriter::~FOnDemandTocWriter()
{
}

FOnDemandTocWriter& FOnDemandTocWriter::operator=(FOnDemandTocWriter&& Other)
{
	Impl = MoveTemp(Other.Impl);
	return *this;
}

TIoStatusOr<uint64> FOnDemandTocWriter::Write(const UE::IoStore::FOnDemandToc& Toc, FArchive& Ar)
{
	return Impl->Write(Toc, Ar);
}

TIoStatusOr<uint64> FOnDemandTocWriter::Write(const UE::IoStore::FOnDemandToc& Toc, const FString& Filename)
{
	TUniquePtr<FArchive> Ar(IFileManager::Get().CreateFileWriter(*Filename));
	if (Ar.IsValid() == false)
	{
		return FIoStatusBuilder(EIoErrorCode::FileOpenFailed)
			<< TEXT("Failed to open '") << Filename << TEXT("'");
	}

	return Impl->Write(Toc, *Ar);
}

////////////////////////////////////////////////////////////////////////////////
namespace V1
{

////////////////////////////////////////////////////////////////////////////////
EIoContainerFlags FOnDemandContainerTocHeaderView::FileContainerFlags() const
{
	return static_cast<EIoContainerFlags>(ContainerEntry->FileContainerFlags);
}

FUtf8StringView	FOnDemandContainerTocHeaderView::GetString(FOnDemandStringEntry StringEntry) const
{
	return FUtf8StringView(StringTable + StringEntry.Offset, StringEntry.Len);
}

////////////////////////////////////////////////////////////////////////////////
FOnDemandTocReader::FOnDemandTocReader(const FString& InFilename, FIoBuffer InBuffer)
	: Filename(InFilename)
	, Buffer(InBuffer)
{
	Header = reinterpret_cast<const FOnDemandTocHeader*>(Buffer.GetData());
	StringTable = reinterpret_cast<const UTF8CHAR*>(Header + 1);
	ContainerEntries = MakeArrayView(
		reinterpret_cast<const FOnDemandContainerEntry*>(StringTable + Header->StringTableLen), Header->ContainerCount);
}

FUtf8StringView FOnDemandTocReader::GetString(FOnDemandStringEntry StringEntry) const
{
	return FUtf8StringView(StringTable + StringEntry.Offset, StringEntry.Len);
}

TIoStatusOr<FOnDemandContainerTocView> FOnDemandTocReader::ReadContainer(
	const FOnDemandContainerEntry& Container,
	FOnDemandTocStorage& Storage,
	EOnDemandTocReaderOptions Options) const
{
	const FOnDemandContainerEntry* Existing = Algo::FindByPredicate(
		ContainerEntries, [&Container](const FOnDemandContainerEntry& Entry) { return &Entry == &Container; });

	if (Existing == nullptr)
	{
		return FIoStatus(EIoErrorCode::NotFound);
	}

	IPlatformFile& Ipf = FPlatformFileManager::Get().GetPlatformFile();

	const int64 ContainerDataOffset = sizeof(FOnDemandTocHeader)
		+ (Header->StringTableLen * sizeof(UTF8CHAR))
		+ (Header->ContainerCount * sizeof(FOnDemandContainerEntry))
		+ Container.DataOffset;

	const int64 ContainerDataSize = Container.DataSize - Container.ContainerHeaderSize;
	if (ContainerDataSize <= 0)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("Unexpected container data size in '")
			<< Filename << TEXT("'");
	}

	const bool bMemoryMap = FPlatformProperties::SupportsMemoryMappedFiles()
		&& EnumHasAnyFlags(Options, EOnDemandTocReaderOptions::MemoryMap);

	if (bMemoryMap)
	{
		FOpenMappedResult OpenResult = Ipf.OpenMappedEx(*Filename);
		if (OpenResult.HasError() == false)
		{
			TUniquePtr<IMappedFileHandle> MappedFile = OpenResult.StealValue();
			TUniquePtr<IMappedFileRegion> Region(MappedFile->MapRegion(ContainerDataOffset, ContainerDataSize));

			if (Region.IsValid())
			{
				Storage = FOnDemandTocStorage(Buffer, MoveTemp(MappedFile), MoveTemp(Region));
			}
		}
	}

	FFileOpenResult OpenResult = Ipf.OpenRead(*Filename, IPlatformFile::EOpenReadFlags::None);
	if (OpenResult.HasError())
	{
		FFileSystemError& Error = OpenResult.GetError();
		return FIoStatusBuilder(EIoErrorCode::FileOpenFailed)
			<< TEXT("Failed to open '") << Filename << TEXT("' reason: ")
			<< Error.GetMessage();
	}

	TUniquePtr<IFileHandle> FileHandle = OpenResult.StealValue();
	if (Storage.IsEmpty())
	{
		if (FileHandle->Seek(ContainerDataOffset) == false)
		{
			return FIoStatusBuilder(EIoErrorCode::FileSeekFailed)
				<< TEXT("Failed to seek to container data in '") << Filename << TEXT("'");
		}

		FIoBuffer ContainerData(ContainerDataSize);
		if (FileHandle->Read(ContainerData.GetData(), ContainerData.GetSize()) == false)
		{
			return FIoStatusBuilder(EIoErrorCode::ReadError)
				<< TEXT("Failed to read container data in '") << Filename << TEXT("'");
		}

		Storage = FOnDemandTocStorage(Buffer, ContainerData);
	}

	const int64 ContainerHeaderOffset = ContainerDataOffset + ContainerDataSize;
	if (FileHandle->Seek(ContainerHeaderOffset) == false)
	{
		return FIoStatusBuilder(EIoErrorCode::FileSeekFailed)
			<< TEXT("Failed to seek to container header in '") << Filename << TEXT("'");
	}

	// The container header is currently copied into a separate buffer
	FIoBuffer ContainerHeaderChunk(Container.ContainerHeaderSize);
	if (FileHandle->Read(ContainerHeaderChunk.GetData(), ContainerHeaderChunk.GetSize()) == false)
	{
		return FIoStatusBuilder(EIoErrorCode::ReadError)
			<< TEXT("Failed to read container header in '") << Filename << TEXT("'");
	}

	FMemoryView ContainerData = Storage.GetView();
	FOnDemandContainerTocView View;
	View.Header = FOnDemandContainerTocHeaderView(Header, StringTable, &Container);

	View.ChunkIds = MakeArrayView(reinterpret_cast<const FIoChunkId*>(ContainerData.GetData()), Container.ChunkCount);
	ContainerData += View.ChunkIds.NumBytes();

	View.ChunkEntries = MakeArrayView(reinterpret_cast<const FOnDemandChunkEntry*>(ContainerData.GetData()), Container.ChunkCount);
	ContainerData += View.ChunkEntries.NumBytes();

	View.BlockSizes = MakeArrayView(reinterpret_cast<const uint32*>(ContainerData.GetData()), Container.BlockCount);
	ContainerData += View.BlockSizes.NumBytes();

	View.BlockHashes = MakeArrayView(reinterpret_cast<const FIoBlockHash*>(ContainerData.GetData()), Container.BlockCount);
	ContainerData += View.BlockHashes.NumBytes();

	View.TagSets = MakeArrayView(reinterpret_cast<const FOnDemandTagSetEntry*>(ContainerData.GetData()), Container.TagSetCount);
	ContainerData += View.TagSets.NumBytes();

	View.TagSetIndices = MakeArrayView(reinterpret_cast<const uint32*>(ContainerData.GetData()), Container.TagSetIndicesCount);
	ContainerData += View.TagSetIndices.NumBytes();

	if (ContainerData.IsEmpty() == false)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("Unexpected container data size in '") << Filename << TEXT("'");
	}

	View.ContainerHeaderChunk = MoveTemp(ContainerHeaderChunk);

	return View;
}

TIoStatusOr<FOnDemandTocReader> FOnDemandTocReader::Read(const FString& Filename)
{
	IPlatformFile& Ipf = FPlatformFileManager::Get().GetPlatformFile();

	const int64 FileSize = Ipf.FileSize(*Filename);
	if (FileSize < int64(sizeof(FOnDemandTocHeader)))
	{
		return FIoStatus(EIoErrorCode::FileOpenFailed);
	}

	FFileOpenResult OpenResult = Ipf.OpenRead(*Filename, IPlatformFile::EOpenReadFlags::None);
	if (OpenResult.HasError())
	{
		FFileSystemError& Error = OpenResult.GetError();
		return FIoStatusBuilder(EIoErrorCode::FileOpenFailed)
			<< TEXT("Failed to open '") << Filename << TEXT("' reason: ")
			<< Error.GetMessage();
	}

	TUniquePtr<IFileHandle> FileHandle = OpenResult.StealValue();

	FOnDemandTocHeader Header;
	if (FileHandle->Read(reinterpret_cast<uint8*>(&Header), sizeof(FOnDemandTocHeader)) == false)
	{
		return FIoStatusBuilder(EIoErrorCode::ReadError)
			<< TEXT("Failed to read container TOC header from '") << Filename << TEXT("'");
	}

	if (Header.Signature.IsValid() == false)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("Invalid TOC signature found in '") << Filename << TEXT("'");
	}

	if (Header.Version.IsValid() == false)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("Invalid TOC version found in '") << Filename << TEXT("'");
	}

	const int64 TotalHeaderSize =
		sizeof(FOnDemandTocHeader) +
		(sizeof(UTF8CHAR) * Header.StringTableLen) +
		(sizeof(FOnDemandContainerEntry) * Header.ContainerCount);

	if (TotalHeaderSize >= FileSize)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("TOC header size greater than file size in '") << Filename << TEXT("'");
	}

	FIoBuffer Buffer(TotalHeaderSize);
	FMutableMemoryView BufferView = Buffer.GetMutableView();
	FMemory::Memcpy(BufferView.GetData(), &Header, sizeof(FOnDemandTocHeader));
	BufferView += sizeof(FOnDemandTocHeader);

	if (FileHandle->Read(reinterpret_cast<uint8*>(BufferView.GetData()), BufferView.GetSize()) == false)
	{
		return FIoStatusBuilder(EIoErrorCode::ReadError)
			<< TEXT("Failed to read container TOC header from '") << Filename << TEXT("'");
	}

	if (FileHandle->SeekFromEnd(-int64(sizeof(FOnDemandTocFooter))) == false)
	{
		return FIoStatusBuilder(EIoErrorCode::FileSeekFailed)
			<< TEXT("Failed to seek to container TOC footer in '") << Filename << TEXT("'");
	}

	FOnDemandTocFooter Footer;
	if (FileHandle->Read(reinterpret_cast<uint8*>(&Footer), sizeof(FOnDemandTocFooter)) == false)
	{
		return FIoStatusBuilder(EIoErrorCode::ReadError)
			<< TEXT("Failed to read container TOC footer from '") << Filename << TEXT("'");
	}

	if (Footer.Signature.IsValid() == false)
	{
		return FIoStatusBuilder(EIoErrorCode::CorruptToc)
			<< TEXT("Invalid TOC footer signature found in '") << Filename << TEXT("'");
	}

	return FOnDemandTocReader(Filename, Buffer);
}

} // V1 

///////////////////////////////////////////////////////////////////////////////
#if WITH_IOSTORE_ONDEMAND_TESTS

class FTmpDirectoryScope
{
public:
	explicit FTmpDirectoryScope(const FString& InDir)
		: Ifm(IFileManager::Get())
		, Dir(InDir)
	{
		const bool bTree			= true;
		const bool bRequireExists	= false;
		Ifm.DeleteDirectory(*Dir, bRequireExists, bTree);
		Ifm.MakeDirectory(*Dir, bTree);
	}

	~FTmpDirectoryScope()
	{
		const bool bTree			= true;
		const bool bRequireExists	= false;
		Ifm.DeleteDirectory(*Dir, bRequireExists, bTree);
	}
private:
	IFileManager& Ifm;
	FString Dir;
};

TEST_CASE("IoStore::OnDemand::Serialization::TOC::V1", "[IoStoreOnDemand][Serialization]")
{
	using namespace UE::IoStore::Serialization;
	using namespace UE::IoStore::Serialization::V1;

	const FString TestBaseDir = "TocTestTmpDir";

	SECTION("SetBlockInfoFromOffsetAndCount")
	{
		const FOnDemandChunkBlockInfo Nfo = FOnDemandChunkBlockInfo::FromOffsetAndCount(46, 2);
		CHECK(Nfo.Size() == 0);
		CHECK(Nfo.Hash() == 0);
		CHECK(Nfo.Offset() == 46);
		CHECK(Nfo.Count() == 2);
	}

	SECTION("SetBlockInfoFromSizeAndHash")
	{
		const FOnDemandChunkBlockInfo Nfo = FOnDemandChunkBlockInfo::FromSizeAndHash(46, 2);
		CHECK(Nfo.Size() == 46);
		CHECK(Nfo.Hash() == 2);
		CHECK(Nfo.Offset() == ~uint32(0));
		CHECK(Nfo.Count() == 1);
	}

	SECTION("ConvertFromLegacyToc")
	{
		const FString TocFilePath = TestBaseDir / TEXT("test.uondemandtoc");
		FTmpDirectoryScope _(TestBaseDir);
		UE::IoStore::FOnDemandToc LegacyToc;

		// Create a legacy TOC
		{
			auto AddEntry = [](FOnDemandTocContainerEntry& Container, FOnDemandTocEntry Entry)
			{
				check(Entry.BlockCount > 0);
				Entry.BlockOffset = Container.BlockSizes.Num();
				for (uint32 Idx = 0; Idx < Entry.BlockCount; ++Idx)
				{
					Container.BlockSizes.Add(Idx + 1);
					Container.BlockHashes.Add(Idx + 1);
				}
				Container.Entries.Add(Entry);
			};

			LegacyToc.Header.BlockSize = 64 << 10;
			LegacyToc.Header.CompressionFormat = TEXT("Oodle");
			LegacyToc.Header.ChunksDirectory = TEXT("iostore/test");
			LegacyToc.Header.HostGroupName = TEXT("myhost");

			FOnDemandTocContainerEntry& Container = LegacyToc.Containers.AddDefaulted_GetRef();
			Container.ContainerName = TEXT("test");
			Container.ContainerId = FIoContainerId::FromName(FName(*Container.ContainerName));

			AddEntry(Container, FOnDemandTocEntry
			{
				.ChunkId	= CreatePackageDataChunkId(FPackageId::FromName(FName(TEXT("MyAssetA")))),
				.RawSize	= 42,
				.BlockCount = 1
			});
			AddEntry(Container, FOnDemandTocEntry
			{
				.ChunkId	= CreatePackageDataChunkId(FPackageId::FromName(FName(TEXT("MyAssetB")))),
				.RawSize	= 42,
				.BlockCount = 2
			});
			AddEntry(Container, FOnDemandTocEntry
			{
				.ChunkId	= CreatePackageDataChunkId(FPackageId::FromName(FName(TEXT("MyAssetC")))),
				.RawSize	= 42,
				.BlockCount = 3
			});

			FOnDemandTocTagSet& TagSet = LegacyToc.TagSets.AddDefaulted_GetRef();
			TagSet.Tag = TEXT("TheTag");
			FOnDemandTocTagSetPackageList& List = TagSet.Packages.AddDefaulted_GetRef();
			List.ContainerIndex = 0;
			List.PackageIndicies.Add(1);
		}

		// Serialize the legacy TOC to the latest format
		{

			FOnDemandTocWriter Writer;
			TIoStatusOr<uint64> Status = Writer.Write(LegacyToc, TocFilePath);
			CHECK(Status.IsOk());
		}

		// Assert
		FOnDemandTocReader Reader = FOnDemandTocReader::Read(TocFilePath).ConsumeValueOrDie();
		CHECK(FString(Reader.ChunksDirectory()) == LegacyToc.Header.ChunksDirectory);
		CHECK(FString(Reader.CompressionFormat()) == LegacyToc.Header.CompressionFormat);
		CHECK(FString(Reader.HostGroupName()) == LegacyToc.Header.HostGroupName);

		for (int32 ContainerIndex = 0; const FOnDemandTocContainerEntry& LegacyContainer : LegacyToc.Containers)
		{
			TConstArrayView<uint32>			LegacyContainerBlockSizes = LegacyContainer.BlockSizes;
			TConstArrayView<FIoBlockHash>	LegacyContainerBlockHashes = LegacyContainer.BlockHashes;

			const FOnDemandContainerEntry& ContainerEntry = Reader.Containers()[ContainerIndex];

			FOnDemandTocStorage Storage;
			FOnDemandContainerTocView Container =
				Reader.ReadContainer(ContainerEntry, Storage, EOnDemandTocReaderOptions::None)
					.ConsumeValueOrDie();

			// Check header
			CHECK(FString(Container.Header.ContainerName()) == LegacyContainer.ContainerName);
			CHECK(Container.Header.ContainerId() == LegacyContainer.ContainerId);
			CHECK(Container.Header.BlockSize() == LegacyToc.Header.BlockSize);

			// Check entries
			for (const FOnDemandTocEntry& LegacyEntry : LegacyContainer.Entries)
			{
				const int32 EntryIndex = Algo::LowerBound(Container.ChunkIds, LegacyEntry.ChunkId);
				CHECK(EntryIndex != INDEX_NONE);
				CHECK(EntryIndex < Container.ChunkIds.Num());

				const FOnDemandChunkEntry& Entry = Container.ChunkEntries[EntryIndex];
				CHECK(Entry.RawSize == LegacyEntry.RawSize);
				CHECK(Entry.BlockInfo.Count() == LegacyEntry.BlockCount);

				// Check compression block size and hash
				TConstArrayView<uint32> LegacyBlockSizes = LegacyContainerBlockSizes.Mid(LegacyEntry.BlockOffset, LegacyEntry.BlockCount);
				TConstArrayView<uint32> BlockSizes = Entry.BlockInfo.Count() > 1
					? Container.BlockSizes.Mid(Entry.BlockInfo.Offset(), Entry.BlockInfo.Count())
					: TConstArrayView<uint32>(Entry.BlockInfo.Data(), 1);
				
				for (int32 Idx = 0; Idx < BlockSizes.Num(); ++Idx)
				{
					CHECK(BlockSizes[Idx] == LegacyBlockSizes[Idx]);
				}

				TConstArrayView<uint32> LegacyBlockHashes = LegacyContainerBlockHashes.Mid(LegacyEntry.BlockOffset, LegacyEntry.BlockCount);
				TConstArrayView<uint32> BlockHashes = Entry.BlockInfo.Count() > 1
					? Container.BlockHashes.Mid(Entry.BlockInfo.Offset(), Entry.BlockInfo.Count())
					: TConstArrayView<uint32>(Entry.BlockInfo.Data() + 1, 1);
				
				for (int32 Idx = 0; Idx < BlockSizes.Num(); ++Idx)
				{
					CHECK(BlockHashes[Idx] == LegacyBlockHashes[Idx]);
				}

				// Check tags
				for (const FOnDemandTagSetEntry& TagEntry : Container.TagSets)
				{
					FString TagName = FString(Container.Header.GetString(TagEntry.Tag));
					const FOnDemandTocTagSet* LegacyTagSet = Algo::FindBy(LegacyToc.TagSets, TagName, &FOnDemandTocTagSet::Tag);
					CHECK(LegacyTagSet != nullptr);
					const FOnDemandTocTagSetPackageList* List = Algo::FindBy(LegacyTagSet->Packages, ContainerIndex, &FOnDemandTocTagSetPackageList::ContainerIndex);
					CHECK(List != nullptr);

					TConstArrayView<uint32> Indices = Container.TagSetIndices.Mid(TagEntry.Offset, TagEntry.Count);
					for (int32 Idx = 0; Idx < Indices.Num(); ++Idx)
					{
						CHECK(Indices[Idx] == List->PackageIndicies[Idx]);
					}
				}
			}

			ContainerIndex++;
		}
	}
}

#endif // WITH_IOSTORE_ONDEMAND_TESTS

} // UE::IoStore::Serialization
