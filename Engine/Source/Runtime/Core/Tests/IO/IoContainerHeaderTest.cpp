// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "IO/IoContainerHeader.h"
#include "Serialization/Archive.h"
#include "Serialization/LargeMemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Templates/AlignmentTemplates.h"
#include "TestHarness.h"
#include "UObject/NameBatchSerialization.h"
#include "UObject/NameTypes.h"

namespace UE::IO::ContainerHeaderTest
{

// Self-relative {uint32 Num, uint32 Offset} views followed by the list elements
template<typename ElementType>
static TArray<uint8> WriteListTable(TConstArrayView<TArray<ElementType>> Lists)
{
	const int32 TableSize = Lists.Num() * 2 * int32(sizeof(uint32));
	TArray<uint8> Out;
	Out.SetNumZeroed(TableSize);
	for (int32 Index = 0; Index < Lists.Num(); ++Index)
	{
		const TArray<ElementType>& List = Lists[Index];
		uint32* View = reinterpret_cast<uint32*>(Out.GetData() + Index * 2 * sizeof(uint32));
		View[0] = List.Num();
		View[1] = List.IsEmpty() ? 0 : uint32(Out.Num() - Index * 2 * sizeof(uint32));
		Out.Append(reinterpret_cast<const uint8*>(List.GetData()), List.Num() * int32(sizeof(ElementType)));
	}
	return Out;
}

static FIoContainerHeader MakeHeader()
{
	FIoContainerHeader Header;
	Header.ContainerId = FIoContainerId::FromName(FName("ContainerHeaderTest"));
	Header.PackageIds = { FPackageId::FromValue(10), FPackageId::FromValue(20), FPackageId::FromValue(30) };

	// {ImportedPackages, ShaderMapHashes} per entry, both with 8 byte elements
	const TArray<uint64> Lists[] = { { 20 }, {}, { 10, 30 }, { 0x1234 }, {}, {} };
	Header.StoreEntries = WriteListTable<uint64>(Lists);

	Header.RedirectsNameMap = { FDisplayNameEntryId(FName("/Game/Source")) };
	Header.LocalizedPackages.Add({ FPackageId::FromValue(20), FMappedName::Create(0, 0, FMappedName::EType::Container) });
	Header.PackageRedirects.Add({ FPackageId::FromValue(40), FPackageId::FromValue(30), FMappedName::Create(0, 0, FMappedName::EType::Container) });

	Header.SoftPackageReferences.bContainsSoftPackageReferences = true;
	Header.SoftPackageReferences.PackageIds = { FPackageId::FromValue(100), FPackageId::FromValue(200) };
	const TArray<uint32> SoftLists[] = { {}, { 0, 1 }, {} };
	Header.SoftPackageReferences.PackageIndices = WriteListTable<uint32>(SoftLists);
	return Header;
}

// Strictly increasing IDs 5 and 50, each referencing RefOnlySoftId; the ordinary graph is created if absent
static constexpr uint64 RefOnlySoftId = 0x0123456789ABCDEFull;

static void AddRefOnlyPackages(FIoContainerHeader& Header)
{
	Header.RefOnlyPackages.PackageIds = { FPackageId::FromValue(5), FPackageId::FromValue(50) };
	Header.RefOnlyPackages.SoftPackageReferences.PackageIds = { FPackageId::FromValue(RefOnlySoftId) };
	const TArray<uint32> RefOnlyLists[] = { { 0 }, { 0 } };
	Header.RefOnlyPackages.SoftPackageReferences.PackageIndices = WriteListTable<uint32>(RefOnlyLists);
	if (!Header.SoftPackageReferences.bContainsSoftPackageReferences)
	{
		Header.SoftPackageReferences.bContainsSoftPackageReferences = true;
		TArray<TArray<uint32>> EmptyLists;
		EmptyLists.SetNum(Header.PackageIds.Num());
		Header.SoftPackageReferences.PackageIndices = WriteListTable<uint32>(EmptyLists);
	}
}

// The RefOnlyPackages (v6) layout written by the 44.10 serializer
static TArray<uint8> SaveRefOnlyPackagesVersion(FIoContainerHeader& Header)
{
	TArray<uint8> Out;
	FMemoryWriter Ar(Out);
	uint32 Signature = FIoContainerHeader::Signature;
	EIoContainerHeaderVersion Version = EIoContainerHeaderVersion::RefOnlyPackages;
	Ar << Signature;
	Ar << Version;
	Ar << Header.ContainerId;
	Ar << Header.PackageIds;
	Ar << Header.StoreEntries;
	Ar << Header.OptionalSegmentPackageIds;
	Ar << Header.OptionalSegmentStoreEntries;
	SaveNameBatch(Header.RedirectsNameMap, Ar);
	Ar << Header.LocalizedPackages;
	Ar << Header.PackageRedirects;
	Ar << Header.RefOnlyPackages.PackageIds;
	const int64 SerialInfoOffset = Ar.Tell();
	FIoContainerHeaderSerialInfo SerialInfo;
	Ar << SerialInfo;
	SerialInfo.Offset = Ar.Tell();
	Ar << Header.SoftPackageReferences;
	if (Header.SoftPackageReferences.bContainsSoftPackageReferences && !Header.RefOnlyPackages.PackageIds.IsEmpty())
	{
		Ar << Header.RefOnlyPackages.SoftPackageReferences;
	}
	SerialInfo.Size = Ar.Tell() - SerialInfo.Offset;
	Ar.Seek(SerialInfoOffset);
	Ar << SerialInfo;
	return Out;
}

static bool LoadWithSoftReferences(FMemoryView Raw, FIoContainerHeader& OutHeader)
{
	FMemoryReaderView Ar(Raw);
	Ar << OutHeader;
	if (Ar.IsError() || OutHeader.SoftPackageReferencesSerialInfo.Size <= 0)
	{
		return false;
	}
	Ar.Seek(OutHeader.SoftPackageReferencesSerialInfo.Offset);
	OutHeader.SerializeSoftPackageReferences(Ar);
	return !Ar.IsError() && Ar.Tell() == OutHeader.SoftPackageReferencesSerialInfo.Offset + OutHeader.SoftPackageReferencesSerialInfo.Size;
}

static void CheckRefOnlyPackages(const FIoContainerHeader& Loaded, const FIoContainerHeader& Source)
{
	CHECK(Loaded.RefOnlyPackages.PackageIds == Source.RefOnlyPackages.PackageIds);
	CHECK(Loaded.RefOnlyPackages.SoftPackageReferences.PackageIds == Source.RefOnlyPackages.SoftPackageReferences.PackageIds);
	CHECK(Loaded.RefOnlyPackages.SoftPackageReferences.PackageIndices == Source.RefOnlyPackages.SoftPackageReferences.PackageIndices);
	CHECK(Loaded.SoftPackageReferences.bContainsSoftPackageReferences == Source.SoftPackageReferences.bContainsSoftPackageReferences);
	CHECK(Loaded.SoftPackageReferences.PackageIds == Source.SoftPackageReferences.PackageIds);
	CHECK(Loaded.SoftPackageReferences.PackageIndices == Source.SoftPackageReferences.PackageIndices);
}

// Byte offset of the only occurrence of Value, or INDEX_NONE
static int64 FindUniqueValue(FMemoryView Raw, uint64 Value)
{
	int64 Found = INDEX_NONE;
	const uint8* Bytes = static_cast<const uint8*>(Raw.GetData());
	for (int64 Offset = 0; Offset + int64(sizeof(Value)) <= int64(Raw.GetSize()); ++Offset)
	{
		if (FMemory::Memcmp(Bytes + Offset, &Value, sizeof(Value)) == 0)
		{
			if (Found != INDEX_NONE)
			{
				return INDEX_NONE;
			}
			Found = Offset;
		}
	}
	return Found;
}

static FIoStatus ReadInPlace(FMemoryView Raw, EIoContainerHeaderReadOptions Options, FIoContainerHeaderStorage& OutStorage)
{
	FIoContainerHeaderView View;
	return FIoContainerHeaderView::Read(FIoBuffer(FIoBuffer::Wrap, Raw), Options, View, OutStorage);
}

// Reports an unknown TotalSize() to bypass the size checks
class FUnknownSizeReader : public FArchive
{
public:
	explicit FUnknownSizeReader(FMemoryView InView)
		: View(InView)
	{
		SetIsLoading(true);
		SetIsPersistent(true);
	}

	virtual void Serialize(void* Data, int64 Num) override
	{
		if (Num <= 0 || IsError())
		{
			return;
		}
		if (Offset + Num > int64(View.GetSize()))
		{
			SetError();
			return;
		}
		FMemory::Memcpy(Data, static_cast<const uint8*>(View.GetData()) + Offset, Num);
		Offset += Num;
	}

	virtual int64 Tell() override
	{
		return Offset;
	}

	virtual int64 TotalSize() override
	{
		return -1;
	}

	virtual void Seek(int64 InPos) override
	{
		Offset = InPos;
	}

private:
	FMemoryView View;
	int64 Offset = 0;
};

static TArray<uint64> Save(FIoContainerHeader& Header)
{
	FLargeMemoryWriter Ar(0, true);
	Ar << Header;
	TArray<uint64> Aligned;
	Aligned.SetNumZeroed(int32(Align(Ar.TotalSize(), sizeof(uint64)) / sizeof(uint64)));
	FMemory::Memcpy(Aligned.GetData(), Ar.GetData(), Ar.TotalSize());
	return Aligned;
}

TEST_CASE("Core::IO::IoContainerHeader::AlignedArrays", "[Core][IO]")
{
	FIoContainerHeader Source = MakeHeader();
	FLargeMemoryWriter SizeAr(0, true);
	SizeAr << Source;
	const int64 RawSize = SizeAr.TotalSize();
	TArray<uint64> Saved = Save(Source);
	const FMemoryView Raw = MakeMemoryView(Saved.GetData(), uint64(RawSize));

	SECTION("operator<< round trip")
	{
		FMemoryReaderView Ar(Raw);
		FIoContainerHeader Loaded;
		Ar << Loaded;
		REQUIRE(!Ar.IsError());
		CHECK(Loaded.ContainerId == Source.ContainerId);
		CHECK(Loaded.PackageIds == Source.PackageIds);
		CHECK(Loaded.StoreEntries == Source.StoreEntries);
		REQUIRE(Loaded.RedirectsNameMap.Num() == 1);
		CHECK(Loaded.RedirectsNameMap[0].ToName(0) == FName("/Game/Source"));
		REQUIRE(Loaded.LocalizedPackages.Num() == 1);
		CHECK(Loaded.LocalizedPackages[0].SourcePackageId == Source.LocalizedPackages[0].SourcePackageId);
		REQUIRE(Loaded.PackageRedirects.Num() == 1);
		CHECK(Loaded.PackageRedirects[0].TargetPackageId == Source.PackageRedirects[0].TargetPackageId);
		CHECK(Ar.Tell() == RawSize);

		// operator<< skips the soft references; they are read from their recorded offset
		const FIoContainerHeaderSerialInfo& SoftInfo = Loaded.SoftPackageReferencesSerialInfo;
		REQUIRE(SoftInfo.Size > 0);
		CHECK(SoftInfo.Offset % sizeof(uint64) == 0);
		// Holds only if the name table padding realigns after the unaligned name batch
		int64 SavedSoftOffset = 0;
		FMemory::Memcpy(&SavedSoftOffset, static_cast<const uint8*>(Raw.GetData()) + SoftInfo.Offset - 2 * sizeof(int64), sizeof(int64));
		CHECK(SavedSoftOffset == SoftInfo.Offset);
		Ar.Seek(SoftInfo.Offset);
		Ar << Loaded.SoftPackageReferences;
		REQUIRE(!Ar.IsError());
		CHECK(Loaded.SoftPackageReferences.PackageIds == Source.SoftPackageReferences.PackageIds);
		CHECK(Loaded.SoftPackageReferences.PackageIndices == Source.SoftPackageReferences.PackageIndices);
	}

	SECTION("Read views the saved arrays")
	{
		FIoContainerHeaderView View;
		FIoContainerHeaderStorage Storage;
		const FIoStatus Status = FIoContainerHeaderView::Read(FIoBuffer(FIoBuffer::Wrap, Raw), EIoContainerHeaderReadOptions::ReadSoftPackageReferences, View, Storage);
		REQUIRE(Status.IsOk());
		CHECK(Storage.GetStorageType() == EIoContainerHeaderStorageType::InPlace);
		const uint8* Base = static_cast<const uint8*>(Raw.GetData());
		CHECK(reinterpret_cast<const uint8*>(View.PackageIds.GetData()) - Base == 24);
		CHECK(reinterpret_cast<const uint8*>(View.StoreEntries.GetData()) - Base == 24 + 8 * Source.PackageIds.Num());
		CHECK(View.ContainerId == Source.ContainerId);
		CHECK(TArray<FPackageId>(View.PackageIds) == Source.PackageIds);
		// Compare bytes to include the lists after the entries
		CHECK(TArray<uint8>(MakeArrayView(reinterpret_cast<const uint8*>(View.StoreEntries.GetData()), Source.StoreEntries.Num())) == Source.StoreEntries);
		CHECK(TArray<FPackageId>(View.SoftPackageIds) == Source.SoftPackageReferences.PackageIds);
		CHECK(TArray<uint8>(MakeArrayView(reinterpret_cast<const uint8*>(View.SoftReferences.GetData()), Source.SoftPackageReferences.PackageIndices.Num()))
			== Source.SoftPackageReferences.PackageIndices);
		CHECK(IsAligned(View.SoftPackageIds.GetData(), alignof(FPackageId)));
		CHECK(View.SoftPackageIds.Num() > 0);
		CHECK(View.SoftReferences.Num() == Source.PackageIds.Num());
		REQUIRE(View.LocalizedPackages.Num() == 1);
		REQUIRE(View.PackageRedirects.Num() == 1);
		CHECK(View.RedirectsNameMap.Num() == 1);
	}

	SECTION("operator<< rejects a header written by a newer version")
	{
		TArray<uint64> Patched = Saved;
		reinterpret_cast<uint32*>(Patched.GetData())[1] = uint32(EIoContainerHeaderVersion::LatestPlusOne);
		FMemoryReaderView Ar(MakeMemoryView(Patched.GetData(), uint64(RawSize)));
		FIoContainerHeader Loaded;
		Ar << Loaded;
		CHECK(Ar.IsError());
	}

	SECTION("operator<< has no reference-only packages for a header without them")
	{
		FIoContainerHeader Loaded;
		REQUIRE(LoadWithSoftReferences(Raw, Loaded));
		CHECK(Loaded.SerializedVersion == EIoContainerHeaderVersion::AlignedArrays);
		CHECK(Loaded.RefOnlyPackages.PackageIds.IsEmpty());
		CHECK(Loaded.RefOnlyPackages.SoftPackageReferences.PackageIds.IsEmpty());
		CHECK(Loaded.AsView().RefOnlyPackages.PackageIds.IsEmpty());
		CHECK(Loaded.AsView().RefOnlyPackages.SoftReferences.IsEmpty());
	}

	SECTION("malformed reference-only package counts and an empty soft reference block are rejected")
	{
		FIoContainerHeader Probe;
		FMemoryReaderView ProbeAr(Raw);
		ProbeAr << Probe;
		REQUIRE(!ProbeAr.IsError());
		const int64 SoftOffset = Probe.SoftPackageReferencesSerialInfo.Offset;

		// Back from the soft block: serial info (16), one redirect (24), one localized package (16), name table counts (16)
		auto CheckRejected = [&Saved, RawSize](int64 ByteOffset, int32 PatchedValue)
		{
			TArray<uint64> Patched = Saved;
			FMemory::Memcpy(reinterpret_cast<uint8*>(Patched.GetData()) + ByteOffset, &PatchedValue, sizeof(PatchedValue));
			const FMemoryView PatchedView = MakeMemoryView(Patched.GetData(), uint64(RawSize));
			FMemoryReaderView Ar(PatchedView);
			FIoContainerHeader Loaded;
			Ar << Loaded;
			CHECK(Ar.IsError());
			FIoContainerHeaderStorage Storage;
			CHECK(ReadInPlace(PatchedView, EIoContainerHeaderReadOptions::ReadSoftPackageReferences, Storage).GetErrorCode() == EIoErrorCode::CorruptToc);
		};
		const int32* Saved32 = reinterpret_cast<const int32*>(Saved.GetData());
		const int64 CountsOffset = SoftOffset - 16 - 24 - 16 - 16;
		REQUIRE(Saved32[CountsOffset / 4] == 1);
		REQUIRE(Saved32[CountsOffset / 4 + 1] == 1);
		REQUIRE(Saved32[CountsOffset / 4 + 2] == 0);
		CheckRejected(CountsOffset + 8, -1);
		CheckRejected(CountsOffset + 8, int32(RawSize / sizeof(FPackageId)));
		CheckRejected(SoftOffset - 8, 0);
	}

	SECTION("operator<< stops at truncated package counts without allocating")
	{
		// Ends after NumPackageIds, so the StoreEntriesSize read fails before anything is allocated
		const uint32 Truncated[] = { uint32(FIoContainerHeader::Signature), uint32(EIoContainerHeaderVersion::AlignedArrays), 0, 0, uint32(MAX_int32) };
		FUnknownSizeReader Ar(MakeMemoryView(Truncated, sizeof(Truncated)));
		FIoContainerHeader Loaded;
		Ar << Loaded;
		CHECK(Ar.IsError());
		CHECK(Loaded.PackageIds.IsEmpty());
		CHECK(Loaded.StoreEntries.IsEmpty());
	}

	SECTION("Read rejects a misaligned header")
	{
		TArray<uint8> Shifted;
		Shifted.SetNumZeroed(int32(RawSize) + 1);
		FMemory::Memcpy(Shifted.GetData() + 1, Raw.GetData(), Raw.GetSize());
		FIoContainerHeaderView View;
		FIoContainerHeaderStorage Storage;
		const FIoStatus Status = FIoContainerHeaderView::Read(
			FIoBuffer(FIoBuffer::Wrap, MakeMemoryView(Shifted).RightChop(1)), EIoContainerHeaderReadOptions::ReadSoftPackageReferences, View, Storage);
		CHECK(Status.GetErrorCode() == EIoErrorCode::InvalidParameter);
		CHECK(Storage.GetStorageType() == EIoContainerHeaderStorageType::Empty);
	}

	SECTION("Read rejects an out of range soft reference index")
	{
		FIoContainerHeader Corrupt = MakeHeader();
		const TArray<uint32> SoftLists[] = { {}, { 0, 2 }, {} };
		Corrupt.SoftPackageReferences.PackageIndices = WriteListTable<uint32>(SoftLists);
		FLargeMemoryWriter CorruptSizeAr(0, true);
		CorruptSizeAr << Corrupt;
		TArray<uint64> CorruptSaved = Save(Corrupt);
		FIoContainerHeaderView View;
		FIoContainerHeaderStorage Storage;
		const FIoStatus Status = FIoContainerHeaderView::Read(
			FIoBuffer(FIoBuffer::Wrap, MakeMemoryView(CorruptSaved.GetData(), uint64(CorruptSizeAr.TotalSize()))),
			EIoContainerHeaderReadOptions::ReadSoftPackageReferences,
			View,
			Storage);
		CHECK(Status.GetErrorCode() == EIoErrorCode::CorruptToc);
	}

	SECTION("Read rejects an out of range redirect name")
	{
		// Saving does not check names, so the out of range index reaches the reader
		FIoContainerHeader Corrupt = MakeHeader();
		Corrupt.PackageRedirects[0].SourcePackageName = FMappedName::Create(1, 0, FMappedName::EType::Container);
		FLargeMemoryWriter CorruptSizeAr(0, true);
		CorruptSizeAr << Corrupt;
		TArray<uint64> CorruptSaved = Save(Corrupt);
		FIoContainerHeaderView View;
		FIoContainerHeaderStorage Storage;
		const FIoStatus Status = FIoContainerHeaderView::Read(
			FIoBuffer(FIoBuffer::Wrap, MakeMemoryView(CorruptSaved.GetData(), uint64(CorruptSizeAr.TotalSize()))),
			EIoContainerHeaderReadOptions::None,
			View,
			Storage);
		CHECK(Status.GetErrorCode() == EIoErrorCode::CorruptToc);
		CHECK(Status.ToString().Contains(TEXT("Container header package redirect name is out of range")));
	}

	SECTION("Read views stay valid when the storage is moved")
	{
		FIoContainerHeaderView View;
		FIoContainerHeaderStorage Storage;
		REQUIRE(FIoContainerHeaderView::Read(FIoBuffer(FIoBuffer::Wrap, Raw), EIoContainerHeaderReadOptions::ReadSoftPackageReferences, View, Storage).IsOk());
		const FPackageId* PackageIds = View.PackageIds.GetData();
		const FFilePackageStoreEntry* StoreEntries = View.StoreEntries.GetData();
		const FPackageId* SoftPackageIds = View.SoftPackageIds.GetData();
		const FDisplayNameEntryId* RedirectsNameMap = View.RedirectsNameMap.GetData();
		const FIoContainerHeaderLocalizedPackage* LocalizedPackages = View.LocalizedPackages.GetData();
		const FIoContainerHeaderPackageRedirect* PackageRedirects = View.PackageRedirects.GetData();

		FIoContainerHeaderStorage Moved = MoveTemp(Storage);
		CHECK(Moved.GetStorageType() == EIoContainerHeaderStorageType::InPlace);
		CHECK(View.PackageIds.GetData() == PackageIds);
		CHECK(View.StoreEntries.GetData() == StoreEntries);
		CHECK(View.SoftPackageIds.GetData() == SoftPackageIds);
		CHECK(View.RedirectsNameMap.GetData() == RedirectsNameMap);
		CHECK(View.LocalizedPackages.GetData() == LocalizedPackages);
		CHECK(View.PackageRedirects.GetData() == PackageRedirects);
		CHECK(TArray<FPackageId>(View.PackageIds) == Source.PackageIds);
		CHECK(TArray<uint8>(MakeArrayView(reinterpret_cast<const uint8*>(View.StoreEntries.GetData()), Source.StoreEntries.Num())) == Source.StoreEntries);
		CHECK(TArray<FPackageId>(View.SoftPackageIds) == Source.SoftPackageReferences.PackageIds);
		REQUIRE(View.RedirectsNameMap.Num() == 1);
		CHECK(View.RedirectsNameMap[0].ToName(0) == FName("/Game/Source"));
		REQUIRE(View.LocalizedPackages.Num() == 1);
		CHECK(View.LocalizedPackages[0].SourcePackageId == Source.LocalizedPackages[0].SourcePackageId);
		REQUIRE(View.PackageRedirects.Num() == 1);
		CHECK(View.PackageRedirects[0].TargetPackageId == Source.PackageRedirects[0].TargetPackageId);
	}

	SECTION("AsView views a deserialized header")
	{
		const FIoContainerHeaderView View = Source.AsView();
		CHECK(View.ContainerId == Source.ContainerId);
		CHECK(View.PackageIds.GetData() == Source.PackageIds.GetData());
		CHECK(View.PackageIds.Num() == Source.PackageIds.Num());
		CHECK(reinterpret_cast<const uint8*>(View.StoreEntries.GetData()) == Source.StoreEntries.GetData());
		CHECK(View.StoreEntries.Num() == Source.PackageIds.Num());
		CHECK(View.SoftReferences.Num() == Source.PackageIds.Num());
		CHECK(View.SoftPackageIds.Num() == Source.SoftPackageReferences.PackageIds.Num());
		CHECK(View.LocalizedPackages.Num() == 1);
		CHECK(View.PackageRedirects.Num() == 1);
		CHECK(View.RedirectsNameMap.Num() == 1);
	}

	SECTION("AsView views survive moving the header into a storage")
	{
		FIoContainerHeader Header = MakeHeader();
		const FIoContainerHeaderView View = Header.AsView();
		const FIoContainerHeaderStorage Storage(MoveTemp(Header));
		CHECK(Storage.GetStorageType() == EIoContainerHeaderStorageType::Deserialized);
		CHECK(TArray<FPackageId>(View.PackageIds) == Source.PackageIds);
	}
}

TEST_CASE("Core::IO::IoContainerHeader::OptionalSegmentPackages", "[Core][IO]")
{
	// Values found once in the saved header, so the corruption section can locate the entry
	static constexpr uint64 FirstImport = 0x0FEDCBA987654321ull;
	static constexpr uint64 SecondImport = 0x0FEDCBA987654322ull;

	FIoContainerHeader Source = MakeHeader();
	Source.OptionalSegmentPackageIds = { FPackageId::FromValue(20) };
	// {ImportedPackages, ShaderMapHashes}, an optional segment has no shader maps
	const TArray<uint64> OptionalLists[] = { { FirstImport, SecondImport }, {} };
	Source.OptionalSegmentStoreEntries = WriteListTable<uint64>(OptionalLists);

	FLargeMemoryWriter SizeAr(0, true);
	SizeAr << Source;
	const int64 RawSize = SizeAr.TotalSize();
	TArray<uint64> Saved = Save(Source);
	const FMemoryView Raw = MakeMemoryView(Saved.GetData(), uint64(RawSize));

	auto CheckOptionalSegment = [&Source](const FIoContainerHeaderView& View)
	{
		REQUIRE(View.OptionalSegmentPackageIds.Num() == 1);
		CHECK(View.OptionalSegmentPackageIds[0] == Source.OptionalSegmentPackageIds[0]);
		REQUIRE(View.OptionalSegmentStoreEntries.Num() == 1);
		const FFilePackageStoreEntry& Entry = View.OptionalSegmentStoreEntries[0];
		REQUIRE(Entry.ImportedPackages.Num() == 2);
		CHECK(Entry.ImportedPackages[0] == FPackageId::FromValue(FirstImport));
		CHECK(Entry.ImportedPackages[1] == FPackageId::FromValue(SecondImport));
		CHECK(Entry.ShaderMapHashes.Num() == 0);
	};

	SECTION("Read views the optional segment entries")
	{
		FIoContainerHeaderView View;
		FIoContainerHeaderStorage Storage;
		REQUIRE(FIoContainerHeaderView::Read(FIoBuffer(FIoBuffer::Wrap, Raw), EIoContainerHeaderReadOptions::None, View, Storage).IsOk());
		CheckOptionalSegment(View);
		CHECK(TArray<FPackageId>(View.PackageIds) == Source.PackageIds);
	}

	SECTION("AsView views the optional segment entries of a deserialized header")
	{
		FMemoryReaderView Ar(Raw);
		FIoContainerHeader Loaded;
		Ar << Loaded;
		REQUIRE(!Ar.IsError());
		CheckOptionalSegment(Loaded.AsView());
	}

	SECTION("A header without optional segment packages has empty optional segment views")
	{
		FIoContainerHeader Header = MakeHeader();
		const FIoContainerHeaderView View = Header.AsView();
		CHECK(View.OptionalSegmentPackageIds.IsEmpty());
		CHECK(View.OptionalSegmentStoreEntries.IsEmpty());
	}

	// Reads the saved header with the entry's ImportedPackages {Num, Offset} view replaced
	auto ReadWithPatchedImportsView = [&Saved, &Raw, RawSize](uint32 Num, uint32 Offset)
	{
		const int64 FirstImportOffset = FindUniqueValue(Raw, FirstImport);
		REQUIRE(FirstImportOffset != INDEX_NONE);
		// The entry's two {Num, Offset} views come right before its lists
		const int64 EntryOffset = FirstImportOffset - int64(2 * 2 * sizeof(uint32));
		TArray<uint64> Corrupt = Saved;
		uint8* ImportsView = reinterpret_cast<uint8*>(Corrupt.GetData()) + EntryOffset;
		uint32 ImportsViewFields[2];
		FMemory::Memcpy(ImportsViewFields, ImportsView, sizeof(ImportsViewFields));
		REQUIRE(ImportsViewFields[0] == 2);
		REQUIRE(ImportsViewFields[1] == 2 * 2 * sizeof(uint32));
		const uint32 PatchedFields[2] = { Num, Offset };
		FMemory::Memcpy(ImportsView, PatchedFields, sizeof(PatchedFields));
		FIoContainerHeaderView View;
		FIoContainerHeaderStorage Storage;
		return FIoContainerHeaderView::Read(
			FIoBuffer(FIoBuffer::Wrap, MakeMemoryView(Corrupt.GetData(), uint64(RawSize))), EIoContainerHeaderReadOptions::None, View, Storage);
	};

	SECTION("Read rejects an optional segment entry with out of bounds imports")
	{
		CHECK(ReadWithPatchedImportsView(2, 1u << 20).GetErrorCode() == EIoErrorCode::CorruptToc);
	}

	SECTION("Read rejects an optional segment entry with misaligned imports")
	{
		// One import one byte past the first one stays inside the 32 byte table, so only the alignment check fails
		const uint32 MisalignedOffset = uint32(2 * 2 * sizeof(uint32) + 1);
		REQUIRE(int32(MisalignedOffset + sizeof(FPackageId)) <= Source.OptionalSegmentStoreEntries.Num());
		CHECK(ReadWithPatchedImportsView(1, MisalignedOffset).GetErrorCode() == EIoErrorCode::CorruptToc);
	}

	// Three entries need 48 bytes, more than the 32 byte table of one entry and its two imports
	FIoContainerHeader Mismatched = MakeHeader();
	Mismatched.OptionalSegmentPackageIds = { FPackageId::FromValue(20), FPackageId::FromValue(21), FPackageId::FromValue(22) };
	Mismatched.OptionalSegmentStoreEntries = Source.OptionalSegmentStoreEntries;
	REQUIRE(Mismatched.OptionalSegmentStoreEntries.Num() < Mismatched.OptionalSegmentPackageIds.Num() * int32(sizeof(FFilePackageStoreEntry)));

	SECTION("Read rejects optional segment store entries smaller than the package count")
	{
		FLargeMemoryWriter MismatchedSizeAr(0, true);
		MismatchedSizeAr << Mismatched;
		TArray<uint64> MismatchedSaved = Save(Mismatched);
		FIoContainerHeaderView View;
		FIoContainerHeaderStorage Storage;
		const FIoStatus Status = FIoContainerHeaderView::Read(
			FIoBuffer(FIoBuffer::Wrap, MakeMemoryView(MismatchedSaved.GetData(), uint64(MismatchedSizeAr.TotalSize()))),
			EIoContainerHeaderReadOptions::None, View, Storage);
		CHECK(Status.GetErrorCode() == EIoErrorCode::CorruptToc);
		CHECK(Status.ToString().Contains(TEXT("smaller than expected")));
	}

	SECTION("AsView exposes no optional segment entries when the store entries are smaller than the package count")
	{
		const FIoContainerHeaderView View = Mismatched.AsView();
		CHECK(View.OptionalSegmentPackageIds.IsEmpty());
		CHECK(View.OptionalSegmentStoreEntries.IsEmpty());
		CHECK(TArray<FPackageId>(View.PackageIds) == Mismatched.PackageIds);
	}
}

TEST_CASE("Core::IO::IoContainerHeader::RefOnlyPackages", "[Core][IO]")
{
	SECTION("operator<< reads a RefOnlyPackages (v6) header")
	{
		FIoContainerHeader Source = MakeHeader();
		AddRefOnlyPackages(Source);
		TArray<uint8> Saved = SaveRefOnlyPackagesVersion(Source);
		FIoContainerHeader Loaded;
		REQUIRE(LoadWithSoftReferences(MakeMemoryView(Saved), Loaded));
		CHECK(Loaded.SerializedVersion == EIoContainerHeaderVersion::RefOnlyPackages);
		CHECK(Loaded.PackageIds == Source.PackageIds);
		CHECK(Loaded.StoreEntries == Source.StoreEntries);
		CheckRefOnlyPackages(Loaded, Source);
	}

	SECTION("operator<< reads a RefOnlyPackages (v6) header without reference-only packages")
	{
		FIoContainerHeader Source = MakeHeader();
		TArray<uint8> Saved = SaveRefOnlyPackagesVersion(Source);
		FIoContainerHeader Loaded;
		REQUIRE(LoadWithSoftReferences(MakeMemoryView(Saved), Loaded));
		CheckRefOnlyPackages(Loaded, Source);
	}

	SECTION("AlignedArrays round trip with reference-only packages")
	{
		// The ordinary graph ends 0 or 4 bytes past 8 byte alignment, so both padding cases are written
		const TArray<uint32> OrdinaryLists[][3] = { { {}, { 0, 1 }, {} }, { {}, { 0 }, {} } };
		for (const TArray<uint32>(&Lists)[3] : OrdinaryLists)
		{
			FIoContainerHeader Source = MakeHeader();
			Source.SoftPackageReferences.PackageIndices = WriteListTable<uint32>(Lists);
			AddRefOnlyPackages(Source);
			FLargeMemoryWriter SizeAr(0, true);
			SizeAr << Source;
			TArray<uint64> Saved = Save(Source);
			const FMemoryView Raw = MakeMemoryView(Saved.GetData(), uint64(SizeAr.TotalSize()));

			FIoContainerHeader Loaded;
			REQUIRE(LoadWithSoftReferences(Raw, Loaded));
			CheckRefOnlyPackages(Loaded, Source);

			const int64 RefOnlySoftIdOffset = FindUniqueValue(Raw, RefOnlySoftId);
			REQUIRE(RefOnlySoftIdOffset != INDEX_NONE);
			CHECK(RefOnlySoftIdOffset % sizeof(uint64) == 0);
		}
	}

	SECTION("AlignedArrays round trip with reference-only packages only")
	{
		FIoContainerHeader Source;
		Source.ContainerId = FIoContainerId::FromName(FName("ContainerHeaderTest"));
		AddRefOnlyPackages(Source);
		FLargeMemoryWriter SizeAr(0, true);
		SizeAr << Source;
		TArray<uint64> Saved = Save(Source);
		FIoContainerHeader Loaded;
		REQUIRE(LoadWithSoftReferences(MakeMemoryView(Saved.GetData(), uint64(SizeAr.TotalSize())), Loaded));
		CHECK(Loaded.PackageIds.IsEmpty());
		CheckRefOnlyPackages(Loaded, Source);
	}

	SECTION("AlignedArrays round trip with reference-only packages and no soft references")
	{
		FIoContainerHeader Source = MakeHeader();
		Source.SoftPackageReferences.Empty();
		Source.RefOnlyPackages.PackageIds = { FPackageId::FromValue(5), FPackageId::FromValue(50) };
		FLargeMemoryWriter SizeAr(0, true);
		SizeAr << Source;
		TArray<uint64> Saved = Save(Source);
		FIoContainerHeader Loaded;
		REQUIRE(LoadWithSoftReferences(MakeMemoryView(Saved.GetData(), uint64(SizeAr.TotalSize())), Loaded));
		CheckRefOnlyPackages(Loaded, Source);
		const FIoContainerHeaderView View = Loaded.AsView();
		CHECK(TArray<FPackageId>(View.RefOnlyPackages.PackageIds) == Source.RefOnlyPackages.PackageIds);
		CHECK(View.RefOnlyPackages.SoftReferences.IsEmpty());
	}

	SECTION("Read returns InvalidParameter and AsView views the deserialized reference-only packages")
	{
		FIoContainerHeader Source = MakeHeader();
		AddRefOnlyPackages(Source);
		FLargeMemoryWriter SizeAr(0, true);
		SizeAr << Source;
		TArray<uint64> Saved = Save(Source);
		const FMemoryView Raw = MakeMemoryView(Saved.GetData(), uint64(SizeAr.TotalSize()));

		for (EIoContainerHeaderReadOptions Options : { EIoContainerHeaderReadOptions::None, EIoContainerHeaderReadOptions::ReadSoftPackageReferences })
		{
			FIoContainerHeaderStorage Storage;
			CHECK(ReadInPlace(Raw, Options, Storage).GetErrorCode() == EIoErrorCode::InvalidParameter);
			CHECK(Storage.GetStorageType() == EIoContainerHeaderStorageType::Empty);
		}

		// Soft references loaded
		{
			FIoContainerHeader Loaded;
			REQUIRE(LoadWithSoftReferences(Raw, Loaded));
			const FIoContainerHeaderView View = Loaded.AsView();
			CHECK(TArray<FPackageId>(View.RefOnlyPackages.PackageIds) == Source.RefOnlyPackages.PackageIds);
			CHECK(TArray<FPackageId>(View.RefOnlyPackages.SoftPackageIds) == Source.RefOnlyPackages.SoftPackageReferences.PackageIds);
			REQUIRE(View.RefOnlyPackages.SoftReferences.Num() == Source.RefOnlyPackages.PackageIds.Num());
			for (const FFilePackageStoreEntrySoftReferences& SoftReferences : View.RefOnlyPackages.SoftReferences)
			{
				REQUIRE(SoftReferences.Indices.Num() == 1);
				CHECK(View.RefOnlyPackages.SoftPackageIds[SoftReferences.Indices[0]] == FPackageId::FromValue(RefOnlySoftId));
			}
		}

		// Soft references not loaded: the reference-only packages are still listed
		{
			FMemoryReaderView Ar(Raw);
			FIoContainerHeader Loaded;
			Ar << Loaded;
			REQUIRE(!Ar.IsError());
			const FIoContainerHeaderView View = Loaded.AsView();
			CHECK(TArray<FPackageId>(View.RefOnlyPackages.PackageIds) == Source.RefOnlyPackages.PackageIds);
			CHECK(View.RefOnlyPackages.SoftPackageIds.IsEmpty());
			CHECK(View.RefOnlyPackages.SoftReferences.IsEmpty());
		}
	}

	SECTION("unsorted or duplicate reference-only package IDs are rejected")
	{
		FIoContainerHeader Source = MakeHeader();
		AddRefOnlyPackages(Source);
		FLargeMemoryWriter SizeAr(0, true);
		SizeAr << Source;
		const int64 RawSize = SizeAr.TotalSize();
		const TArray<uint64> Saved = Save(Source);
		const FMemoryView Raw = MakeMemoryView(Saved.GetData(), uint64(RawSize));
		const int64 FirstIdOffset = FindUniqueValue(Raw, 5);
		REQUIRE(FirstIdOffset != INDEX_NONE);
		REQUIRE(FindUniqueValue(Raw, 50) == FirstIdOffset + int64(sizeof(uint64)));

		for (uint64 Second : { uint64(5), uint64(4) })
		{
			TArray<uint64> Patched = Saved;
			FMemory::Memcpy(reinterpret_cast<uint8*>(Patched.GetData()) + FirstIdOffset + sizeof(uint64), &Second, sizeof(Second));
			const FMemoryView PatchedView = MakeMemoryView(Patched.GetData(), uint64(RawSize));
			FMemoryReaderView Ar(PatchedView);
			FIoContainerHeader Loaded;
			Ar << Loaded;
			CHECK(Ar.IsError());
			FIoContainerHeaderStorage Storage;
			CHECK(ReadInPlace(PatchedView, EIoContainerHeaderReadOptions::ReadSoftPackageReferences, Storage).GetErrorCode() == EIoErrorCode::CorruptToc);
		}
	}

	SECTION("Trim keeps an empty soft reference graph for kept reference-only packages")
	{
		FIoContainerHeader Source = MakeHeader();
		AddRefOnlyPackages(Source);
		const FPackageId ToKeep[] = { FPackageId::FromValue(10), FPackageId::FromValue(50) };
		TIoStatusOr<FIoContainerHeader> Trimmed = FIoContainerHeader::Trim(Source, ToKeep);
		REQUIRE(Trimmed.IsOk());
		FIoContainerHeader Result = Trimmed.ConsumeValueOrDie();
		CHECK(Result.PackageIds == TArray<FPackageId>({ FPackageId::FromValue(10) }));
		CHECK(Result.RefOnlyPackages.PackageIds == TArray<FPackageId>({ FPackageId::FromValue(50) }));
		CHECK(Result.SoftPackageReferences.bContainsSoftPackageReferences);
		CHECK(Result.SoftPackageReferences.PackageIds.IsEmpty());
		CHECK(Result.RefOnlyPackages.SoftPackageReferences.PackageIds == TArray<FPackageId>({ FPackageId::FromValue(RefOnlySoftId) }));

		FLargeMemoryWriter SizeAr(0, true);
		SizeAr << Result;
		TArray<uint64> Saved = Save(Result);
		FIoContainerHeader Loaded;
		REQUIRE(LoadWithSoftReferences(MakeMemoryView(Saved.GetData(), uint64(SizeAr.TotalSize())), Loaded));
		CheckRefOnlyPackages(Loaded, Result);
	}

	SECTION("Trim drops the soft reference graphs when no reference-only package is kept")
	{
		FIoContainerHeader Source = MakeHeader();
		AddRefOnlyPackages(Source);
		const FPackageId ToKeep[] = { FPackageId::FromValue(10) };
		TIoStatusOr<FIoContainerHeader> Trimmed = FIoContainerHeader::Trim(Source, ToKeep);
		REQUIRE(Trimmed.IsOk());
		const FIoContainerHeader Result = Trimmed.ConsumeValueOrDie();
		CHECK(Result.RefOnlyPackages.PackageIds.IsEmpty());
		CHECK(!Result.SoftPackageReferences.bContainsSoftPackageReferences);
		CHECK(Result.RefOnlyPackages.SoftPackageReferences.PackageIds.IsEmpty());
	}
}

} // namespace UE::IO::ContainerHeaderTest

#endif
