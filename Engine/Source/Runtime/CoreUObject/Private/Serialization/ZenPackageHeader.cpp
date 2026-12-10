// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Serialization/ZenPackageHeader.h"

#include "Serialization/MemoryReader.h"
#include "Templates/Function.h"

#if WITH_OFFSET_TABLE

namespace UE::ZenPackageHeader::Private
{

struct FRowDesc
{
	FPackageOffsetTable::FFourCc FourCc;
	bool bRequired;
};

static const FRowDesc& GetRowDesc(EZenPackageRow Row)
{
	static const FRowDesc RowDescs[] = {
		{ "zver", false },	// Versioning
		{ "znam", true },	// NameMap
		{ "zieh", true },	// ImportedPublicExportHashes
		{ "zimp", true },	// ImportMap
		{ "zexp", true },	// ExportMap
		{ "zcim", false },	// CellImportMap
		{ "zcem", false },	// CellExportMap
		{ "zebe", true },	// ExportBundleEntries
		{ "zdbh", true },	// DependencyBundleHeaders
		{ "zdbe", true },	// DependencyBundleEntries
		{ "zipn", true },	// ImportedPackageNames
		{ "zbdm", false },	// BulkDataLookupTable
		{ "zibd", false },	// InlineBulkData
	};
	static_assert(UE_ARRAY_COUNT(RowDescs) == uint8(EZenPackageRow::Count));
	check(Row < EZenPackageRow::Count);
	return RowDescs[uint8(Row)];
}

static FString ToString(FPackageOffsetTable::FFourCc FourCc)
{
	return FString::ConstructFromPtrSize(FourCc.Value, FPackageOffsetTable::FFourCc::CcNum);
}

static uint32 CountRows(const FPackageOffsetTableView& Table, FPackageOffsetTable::FFourCc FourCc)
{
	uint32 Count = 0;
	for (uint32 Index = 0; Index < Table.Num(); ++Index)
	{
		const FPackageOffsetTable::FSlot Slot = Table.Get(Index);
		Count += FMemory::Memcmp(Slot.FourCc, FourCc.Value, sizeof(Slot.FourCc)) == 0 ? 1 : 0;
	}
	return Count;
}

// The bytes of the row's span, none for an absent row that is not required; false when a required row is absent or the span
// runs past the end of Memory
static bool GetRowData(const FPackageOffsetTableView& Table, FMemoryView Memory, EZenPackageRow Row, FMemoryView& OutData)
{
	const FRowDesc& RowDesc = GetRowDesc(Row);
	const FPackageOffsetTable::FSpan Span = Table.Find(RowDesc.FourCc);
	if (!Span)
	{
		OutData = FMemoryView();
		return !RowDesc.bRequired;
	}
	OutData = Memory.Mid(uint64(Span.Offset), uint64(Span.Size));
	return OutData.GetSize() == uint64(Span.Size);
}

// A row of fixed-size elements; false also when its span is not a whole number of elements
template <typename ElementType>
static bool GetRowArray(const FPackageOffsetTableView& Table, FMemoryView Memory, EZenPackageRow Row, TArrayView<const ElementType>& OutArray)
{
	FMemoryView Data;
	if (!GetRowData(Table, Memory, Row, Data) || Data.GetSize() % sizeof(ElementType) != 0)
	{
		return false;
	}
	OutArray = TArrayView<const ElementType>(static_cast<const ElementType*>(Data.GetData()), int32(Data.GetSize() / sizeof(ElementType)));
	return true;
}

// A serialized row must be read to exactly the end of its span
static bool SerializeRow(FMemoryView Data, TFunctionRef<void(FArchive&)> Serialize)
{
	FMemoryReaderView Reader(Data);
	Serialize(Reader);
	return !Reader.IsError() && Reader.Tell() == int64(Data.GetSize());
}

static FZenPackageHeader MakeView(FMemoryView Memory, FString& OutError)
{
	FZenPackageHeader PackageHeader;
	if (Memory.GetSize() < sizeof(FZenPackageSummary))
	{
		OutError = FString::Printf(TEXT("Corrupted package: MemorySize=%llu, header is smaller than summary"), Memory.GetSize());
		return PackageHeader;
	}

	const FZenPackageSummary* PackageSummary = static_cast<const FZenPackageSummary*>(Memory.GetData());
	PackageHeader.PackageSummary = PackageSummary;
	checkf(PackageSummary->HeaderSize <= Memory.GetSize(), TEXT("Corrupted package: HeaderSize=%u exceeds MemorySize=%llu"), PackageSummary->HeaderSize, Memory.GetSize());

	// Every row is read whatever failed before it: a failed read leaves its view empty, and a header with any failure is not
	// usable, so only the first one is reported, at the end
	FString FirstError;
	auto SetCorrupt = [&FirstError](FString What)
	{
		if (FirstError.IsEmpty())
		{
			FirstError = MoveTemp(What);
		}
	};
	auto CheckRow = [&SetCorrupt](EZenPackageRow Row, bool bRead)
	{
		if (!bRead)
		{
			SetCorrupt(FString::Printf(TEXT("malformed row '%s'"), *ToString(GetRowDesc(Row).FourCc)));
		}
	};

	if (PackageSummary->HeaderSize < sizeof(FZenPackageSummary))
	{
		SetCorrupt(TEXT("header size"));
	}

	// The header's rows lie in the header; only the bulkdata rows, read last, follow the export data
	const FMemoryView HeaderMemory = Memory.Left(PackageSummary->HeaderSize);
	PackageHeader.OffsetTable = FPackageOffsetTableView::Make(HeaderMemory.RightChop(sizeof(FZenPackageSummary)));
	const FPackageOffsetTableView& Table = PackageHeader.OffsetTable;
	if (!Table.IsValid())
	{
		SetCorrupt(TEXT("invalid offset table"));
	}

	for (uint8 RowIndex = 0; RowIndex < uint8(EZenPackageRow::Count); ++RowIndex)
	{
		const FRowDesc& RowDesc = GetRowDesc(EZenPackageRow(RowIndex));
		const uint32 Count = CountRows(Table, RowDesc.FourCc);
		if (Count > 1 || (Count == 0 && RowDesc.bRequired))
		{
			SetCorrupt(FString::Printf(TEXT("%s row '%s'"), Count == 0 ? TEXT("missing") : TEXT("duplicated"), *ToString(RowDesc.FourCc)));
		}
	}

	FMemoryView Data;
	if (Table.Find(GetRowDesc(EZenPackageRow::Versioning).FourCc))
	{
		FZenPackageVersioningInfo& VersioningInfo = PackageHeader.VersioningInfo.Emplace();
		CheckRow(EZenPackageRow::Versioning, GetRowData(Table, HeaderMemory, EZenPackageRow::Versioning, Data)
			&& SerializeRow(Data, [&VersioningInfo](FArchive& Ar) { Ar << VersioningInfo; }));
	}

	bool bNameMapRead = false;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(LoadPackageNameMap);
		bNameMapRead = GetRowData(Table, HeaderMemory, EZenPackageRow::NameMap, Data)
			&& SerializeRow(Data, [&PackageHeader](FArchive& Ar) { PackageHeader.NameMap.Load(Ar, FMappedName::EType::Package); });
		CheckRow(EZenPackageRow::NameMap, bNameMapRead);
	}
	// A name map that was not loaded has no type yet, and looking a name up in it asserts
	if (bNameMapRead && !PackageHeader.NameMap.TryGetName(PackageSummary->Name, PackageHeader.PackageName))
	{
		SetCorrupt(TEXT("package name not in the name map"));
	}

	CheckRow(EZenPackageRow::ImportedPublicExportHashes,
		GetRowArray(Table, HeaderMemory, EZenPackageRow::ImportedPublicExportHashes, PackageHeader.ImportedPublicExportHashes));
	CheckRow(EZenPackageRow::ImportMap, GetRowArray(Table, HeaderMemory, EZenPackageRow::ImportMap, PackageHeader.ImportMap));
	CheckRow(EZenPackageRow::ExportMap, GetRowArray(Table, HeaderMemory, EZenPackageRow::ExportMap, PackageHeader.ExportMap));
	CheckRow(EZenPackageRow::CellImportMap, GetRowArray(Table, HeaderMemory, EZenPackageRow::CellImportMap, PackageHeader.CellImportMap));
	CheckRow(EZenPackageRow::CellExportMap, GetRowArray(Table, HeaderMemory, EZenPackageRow::CellExportMap, PackageHeader.CellExportMap));
	PackageHeader.ExportCount = PackageHeader.ExportMap.Num();

	CheckRow(EZenPackageRow::ExportBundleEntries,
		GetRowArray(Table, HeaderMemory, EZenPackageRow::ExportBundleEntries, PackageHeader.ExportBundleEntries));
	const int32 ExportBundleEntryNum = int32(PackageHeader.ExportCount + PackageHeader.CellExportMap.Num()) * FExportBundleEntry::ExportCommandType_Count;
	if (PackageHeader.ExportBundleEntries.Num() != ExportBundleEntryNum)
	{
		SetCorrupt(TEXT("export bundle entry count"));
	}

	CheckRow(EZenPackageRow::DependencyBundleHeaders,
		GetRowArray(Table, HeaderMemory, EZenPackageRow::DependencyBundleHeaders, PackageHeader.DependencyBundleHeaders));
	CheckRow(EZenPackageRow::DependencyBundleEntries,
		GetRowArray(Table, HeaderMemory, EZenPackageRow::DependencyBundleEntries, PackageHeader.DependencyBundleEntries));

#if WITH_EDITOR
	// Only read the imported package names in editor builds where we need to interact with uncooked packages
	{
		FZenPackageImportedPackageNamesContainer Container;
		CheckRow(EZenPackageRow::ImportedPackageNames, GetRowData(Table, HeaderMemory, EZenPackageRow::ImportedPackageNames, Data)
			&& SerializeRow(Data, [&Container](FArchive& Ar) { Ar << Container; }));
		PackageHeader.ImportedPackageNames = MoveTemp(Container.Names);
	}
#endif

	// With payloads but no lookup table, the loader would read the bulkdata metadata from the exports, where it is not
	if (CountRows(Table, GetRowDesc(EZenPackageRow::InlineBulkData).FourCc) > 0
		&& CountRows(Table, GetRowDesc(EZenPackageRow::BulkDataLookupTable).FourCc) == 0)
	{
		SetCorrupt(TEXT("inline bulkdata present without its lookup table"));
	}

	// The lookup table and the inline payloads follow the export data, so a view of exactly the header has neither
	PackageHeader.bHasInlineBulkDataSection = true;
	if (Memory.GetSize() > PackageSummary->HeaderSize)
	{
		// Exports are read at these offsets from the end of the header, with no other check
		const uint64 ExportDataSize = Memory.GetSize() - PackageSummary->HeaderSize;
		auto CheckExport = [&SetCorrupt, ExportDataSize](uint64 SerialOffset, uint64 SerialSize)
		{
			if (SerialSize > ExportDataSize || SerialOffset > ExportDataSize - SerialSize)
			{
				SetCorrupt(TEXT("export outside of the package data"));
			}
		};
		for (const FExportMapEntry& Export : PackageHeader.ExportMap)
		{
			CheckExport(Export.CookedSerialOffset, Export.CookedSerialSize);
		}
		for (const FCellExportMapEntry& CellExport : PackageHeader.CellExportMap)
		{
			CheckExport(CellExport.CookedSerialOffset, CellExport.CookedSerialSize);
		}

		CheckRow(EZenPackageRow::BulkDataLookupTable,
			GetRowArray(Table, Memory, EZenPackageRow::BulkDataLookupTable, PackageHeader.BulkDataLookupTable));
		// The payloads are read through the lookup table's entries; their row is only checked to be in the chunk
		CheckRow(EZenPackageRow::InlineBulkData, GetRowData(Table, Memory, EZenPackageRow::InlineBulkData, Data));
	}

	if (!FirstError.IsEmpty())
	{
		OutError = PackageHeader.PackageName.IsNone()
			? FString::Printf(TEXT("Corrupt Zen header: %s"), *FirstError)
			: FString::Printf(TEXT("Corrupt Zen header: %s in package %s"), *FirstError, *PackageHeader.PackageName.ToString());
		return FZenPackageHeader();
	}
	return PackageHeader;
}

} // namespace UE::ZenPackageHeader::Private

FPackageOffsetTable::FFourCc FZenPackageHeader::GetRowFourCc(EZenPackageRow Row)
{
	return UE::ZenPackageHeader::Private::GetRowDesc(Row).FourCc;
}

bool FZenPackageHeader::IsRowRequired(EZenPackageRow Row)
{
	return UE::ZenPackageHeader::Private::GetRowDesc(Row).bRequired;
}

#endif // WITH_OFFSET_TABLE

FZenPackageHeader FZenPackageHeader::MakeView(FMemoryView Memory)
{
	FString Error;
	FZenPackageHeader Result = MakeView(Memory, Error);
	if (!Error.IsEmpty())
	{
		UE_LOGF(LogStreaming, Fatal, "%ls", *Error);
	}
	return Result;
}

#if !WITH_OFFSET_TABLE
static FZenPackageHeader MakeLegacyView(FMemoryView Memory, FString& OutError)
{
	FZenPackageHeader PackageHeader;
	if (Memory.GetSize() < sizeof(FZenPackageSummary))
	{
		OutError = FString::Printf(TEXT("Corrupted package: MemorySize=%llu is smaller than FZenPackageSummary"), Memory.GetSize());
		return PackageHeader;
	}

	const uint8* PackageHeaderDataPtr = reinterpret_cast<const uint8*>(Memory.GetData());
	const FZenPackageSummary* PackageSummary = reinterpret_cast<const FZenPackageSummary*>(PackageHeaderDataPtr);
	PackageHeader.PackageSummary = PackageSummary;
	checkf(PackageSummary->HeaderSize <= Memory.GetSize(), TEXT("Corrupted package: HeaderSize=%u exceeds MemorySize=%llu"), PackageSummary->HeaderSize, Memory.GetSize());

	TArrayView<const uint8> PackageHeaderDataView(PackageHeaderDataPtr + sizeof(FZenPackageSummary), PackageHeader.PackageSummary->HeaderSize - sizeof(FZenPackageSummary));
	FMemoryReaderView PackageHeaderDataReader(PackageHeaderDataView);
	if (PackageHeader.PackageSummary->bHasVersioningInfo)
	{
		PackageHeader.VersioningInfo.Emplace();
		PackageHeaderDataReader << PackageHeader.VersioningInfo.GetValue();
	}
	const FZenPackageVersioningInfo* LocalVersioningInfo = PackageHeader.VersioningInfo.GetPtrOrNull();

	FZenPackageCellOffsets CellOffsets;
	if (LocalVersioningInfo == nullptr || LocalVersioningInfo->PackageVersion >= EUnrealEngineObjectUE5Version::VERSE_CELLS)
	{
		PackageHeaderDataReader << CellOffsets.CellImportMapOffset;
		PackageHeaderDataReader << CellOffsets.CellExportMapOffset;
	}
	else
	{
		CellOffsets.CellImportMapOffset = PackageSummary->ExportBundleEntriesOffset;
		CellOffsets.CellExportMapOffset = PackageSummary->ExportBundleEntriesOffset;
	}

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(LoadPackageNameMap);
		PackageHeader.NameMap.Load(PackageHeaderDataReader, FMappedName::EType::Package);
	}
	PackageHeader.PackageName = PackageHeader.NameMap.GetName(PackageHeader.PackageSummary->Name);
	
	// Unversioned packages cannot be told apart, so they must all use the section. Cooks from before it was added must be recooked.
	const bool bHasInlineBulkDataSection = LocalVersioningInfo == nullptr || LocalVersioningInfo->ZenVersion >= EZenPackageVersion::InlineBulkDataSection;
	PackageHeader.bHasInlineBulkDataSection = bHasInlineBulkDataSection;
	if (!bHasInlineBulkDataSection && LocalVersioningInfo != nullptr && LocalVersioningInfo->PackageVersion >= EUnrealEngineObjectUE5Version::DATA_RESOURCES)
	{
		int64 BulkDataLookupTableSize = 0;
		uint64 BulkDataPad = 0;
		PackageHeaderDataReader << BulkDataPad;
		uint8 PadBytes[sizeof(uint64)] = {};
		PackageHeaderDataReader.Serialize(PadBytes, BulkDataPad);
		PackageHeaderDataReader << BulkDataLookupTableSize;
		const uint8* BulkDataLookupTableData = PackageHeaderDataPtr + sizeof(FZenPackageSummary) + PackageHeaderDataReader.Tell();
		PackageHeader.BulkDataLookupTable = MakeArrayView(reinterpret_cast<const FZenBulkDataLookupTableEntry*>(BulkDataLookupTableData), BulkDataLookupTableSize / sizeof(FZenBulkDataLookupTableEntry));
	}

	PackageHeader.ImportedPublicExportHashes = TArrayView<const uint64>(
		reinterpret_cast<const uint64*>(PackageHeaderDataPtr + PackageSummary->ImportedPublicExportHashesOffset),
		(PackageSummary->ImportMapOffset - PackageSummary->ImportedPublicExportHashesOffset) / sizeof(uint64));
	PackageHeader.ImportMap = TArrayView<const FPackageObjectIndex>(
		reinterpret_cast<const FPackageObjectIndex*>(PackageHeaderDataPtr + PackageSummary->ImportMapOffset),
		(PackageSummary->ExportMapOffset - PackageSummary->ImportMapOffset) / sizeof(FPackageObjectIndex));
	PackageHeader.ExportMap = TArrayView<const FExportMapEntry>(
		reinterpret_cast<const FExportMapEntry*>(PackageHeaderDataPtr + PackageSummary->ExportMapOffset),
		(CellOffsets.CellImportMapOffset - PackageSummary->ExportMapOffset) / sizeof(FExportMapEntry));
	PackageHeader.CellImportMap = TArrayView<const FPackageObjectIndex>(
		reinterpret_cast<const FPackageObjectIndex*>(PackageHeaderDataPtr + CellOffsets.CellImportMapOffset),
		(CellOffsets.CellExportMapOffset - CellOffsets.CellImportMapOffset) / sizeof(FPackageObjectIndex));
	PackageHeader.CellExportMap = TArrayView<const FCellExportMapEntry>(
		reinterpret_cast<const FCellExportMapEntry*>(PackageHeaderDataPtr + CellOffsets.CellExportMapOffset),
		(PackageSummary->ExportBundleEntriesOffset - CellOffsets.CellExportMapOffset) / sizeof(FCellExportMapEntry));
	PackageHeader.ExportCount = PackageHeader.ExportMap.Num();

	if (bHasInlineBulkDataSection && Memory.GetSize() > PackageSummary->HeaderSize)
	{
		// The lookup table follows the export data so the memory view must contain the whole package chunk. The
		// section always adds at least the table size after the header, so a view of exactly HeaderSize bytes is a
		// header-only read and has no table. The comparisons are written so that corrupt offsets and sizes cannot
		// overflow.
		const uint64 MemorySize = Memory.GetSize();
		uint64 LastExportEnd = 0;
		bool bExportOutOfRange = false;
		auto AddExport = [MemorySize, &LastExportEnd, &bExportOutOfRange](uint64 SerialOffset, uint64 SerialSize)
		{
			if (SerialSize > MemorySize || SerialOffset > MemorySize - SerialSize)
			{
				bExportOutOfRange = true;
				return;
			}
			LastExportEnd = FMath::Max(LastExportEnd, SerialOffset + SerialSize);
		};
		for (const FExportMapEntry& Export : PackageHeader.ExportMap)
		{
			AddExport(Export.CookedSerialOffset, Export.CookedSerialSize);
		}
		for (const FCellExportMapEntry& CellExport : PackageHeader.CellExportMap)
		{
			AddExport(CellExport.CookedSerialOffset, CellExport.CookedSerialSize);
		}

		if (bExportOutOfRange)
		{
			OutError = FString::Printf(TEXT("Corrupt Zen header in package %s, an export is outside of the package data (Size=%llu)"),
				*PackageHeader.PackageName.ToString(), MemorySize);
			return PackageHeader;
		}

		const uint64 BulkDataLookupTableOffset = Align(PackageSummary->HeaderSize + LastExportEnd, sizeof(uint64));
		if (MemorySize < sizeof(int64) || BulkDataLookupTableOffset > MemorySize - sizeof(int64))
		{
			OutError = FString::Printf(TEXT("Corrupt Zen header in package %s, the bulkdata lookup table offset %llu is outside of the package data (Size=%llu)"),
				*PackageHeader.PackageName.ToString(), BulkDataLookupTableOffset, Memory.GetSize());
			return PackageHeader;
		}

		int64 BulkDataLookupTableSize = 0;
		FMemory::Memcpy(&BulkDataLookupTableSize, PackageHeaderDataPtr + BulkDataLookupTableOffset, sizeof(int64));
		const uint64 BulkDataLookupTableDataOffset = BulkDataLookupTableOffset + sizeof(int64);
		if (BulkDataLookupTableSize < 0 || static_cast<uint64>(BulkDataLookupTableSize) > MemorySize - BulkDataLookupTableDataOffset
			|| BulkDataLookupTableSize % sizeof(FZenBulkDataLookupTableEntry) != 0)
		{
			OutError = FString::Printf(TEXT("Corrupt Zen header in package %s, BulkDataLookupTableSize=%lld is not a whole number of entries inside of the package data (Offset=%llu, Size=%llu)"),
				*PackageHeader.PackageName.ToString(), BulkDataLookupTableSize, BulkDataLookupTableDataOffset, Memory.GetSize());
			return PackageHeader;
		}

		const uint8* BulkDataLookupTableData = PackageHeaderDataPtr + BulkDataLookupTableDataOffset;
		PackageHeader.BulkDataLookupTable = MakeArrayView(reinterpret_cast<const FZenBulkDataLookupTableEntry*>(BulkDataLookupTableData), BulkDataLookupTableSize / sizeof(FZenBulkDataLookupTableEntry));
	}

	const uint64 ExportBundleEntriesSize = PackageHeader.PackageSummary->DependencyBundleHeadersOffset - PackageHeader.PackageSummary->ExportBundleEntriesOffset;
	const int32 ExportBundleEntriesCount = static_cast<int32>(ExportBundleEntriesSize / sizeof(FExportBundleEntry));

	if (ExportBundleEntriesCount != (PackageHeader.ExportCount + PackageHeader.CellExportMap.Num()) * FExportBundleEntry::ExportCommandType_Count)
	{
		OutError = FString::Printf(TEXT("Corrupt Zen header in package %s"), *PackageHeader.PackageName.ToString());
		return PackageHeader;
	}

	PackageHeader.ExportBundleEntries = TArrayView<const FExportBundleEntry>(
		reinterpret_cast<const FExportBundleEntry*>(PackageHeaderDataPtr + PackageHeader.PackageSummary->ExportBundleEntriesOffset),
		ExportBundleEntriesCount);
	PackageHeader.DependencyBundleHeaders = TArrayView<const FDependencyBundleHeader>(
		reinterpret_cast<const FDependencyBundleHeader*>(PackageHeaderDataPtr + PackageSummary->DependencyBundleHeadersOffset),
		(PackageSummary->DependencyBundleEntriesOffset - PackageSummary->DependencyBundleHeadersOffset) / sizeof(FDependencyBundleHeader));
	PackageHeader.DependencyBundleEntries = TArrayView<const FDependencyBundleEntry>(
		reinterpret_cast<const FDependencyBundleEntry*>(PackageHeaderDataPtr + PackageSummary->DependencyBundleEntriesOffset),
		(PackageSummary->ImportedPackageNamesOffset - PackageSummary->DependencyBundleEntriesOffset) / sizeof(FDependencyBundleEntry));

#if WITH_EDITOR
	// Only read the imported package names in editor builds where we need to interact with uncooked packages
	TArrayView<const uint8> ImportedPackageNamesDataView(PackageHeaderDataPtr + PackageSummary->ImportedPackageNamesOffset, PackageSummary->HeaderSize - PackageSummary->ImportedPackageNamesOffset);
	FMemoryReaderView ImportedPackageNamesDataReader(ImportedPackageNamesDataView);
	FZenPackageImportedPackageNamesContainer Container;
	ImportedPackageNamesDataReader << Container;
	PackageHeader.ImportedPackageNames = MoveTemp(Container.Names);
#endif

	return PackageHeader;
}
#endif // !WITH_OFFSET_TABLE

FZenPackageHeader FZenPackageHeader::MakeView(FMemoryView Memory, FString& OutError)
{
	OutError.Reset();
#if WITH_OFFSET_TABLE
	return UE::ZenPackageHeader::Private::MakeView(Memory, OutError);
#else
	return MakeLegacyView(Memory, OutError);
#endif
}

void FZenPackageHeader::Reset()
{
	PackageSummary = nullptr;
	bHasInlineBulkDataSection = false;
	ImportedPublicExportHashes = TArrayView<const uint64>();
	ImportMap = TArrayView<const FPackageObjectIndex>();
	ExportMap = TArrayView<const FExportMapEntry>();
	CellImportMap = TArrayView<const FPackageObjectIndex>();
	CellExportMap = TArrayView<const FCellExportMapEntry>();
	BulkDataLookupTable = TArrayView<const FZenBulkDataLookupTableEntry>();
	ExportBundleEntries = TArrayView<const FExportBundleEntry>();
	DependencyBundleHeaders = TArrayView<const FDependencyBundleHeader>();
	DependencyBundleEntries = TArrayView<const FDependencyBundleEntry>();
#if WITH_OFFSET_TABLE
	OffsetTable = FPackageOffsetTableView();
#endif
}
