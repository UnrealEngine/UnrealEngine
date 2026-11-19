// Copyright Epic Games, Inc. All Rights Reserved.

#include "Serialization/ZenPackageHeader.h"

#include "Serialization/MemoryReader.h"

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

FZenPackageHeader FZenPackageHeader::MakeView(FMemoryView Memory, FString& OutError)
{
	OutError.Reset();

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

#if WITH_OFFSET_TABLE
	// Memory is the whole chunk: the table's overflow block and the sections it points at follow the exports
	if (const uint32 OffsetTableOffset = PackageSummary->OffsetTableOffset; OffsetTableOffset != 0)
	{
		FMemoryReaderView ChunkReader(Memory);
		bool bOffsetTableRead = OffsetTableOffset < PackageSummary->HeaderSize;
		if (bOffsetTableRead)
		{
			ChunkReader.Seek(OffsetTableOffset);
			bOffsetTableRead = PackageHeader.OffsetTable.Read(ChunkReader);
		}
		if (!bOffsetTableRead)
		{
			OutError = FString::Printf(TEXT("Corrupt offset table at offset %u in package %s"), OffsetTableOffset, *PackageHeader.PackageName.ToString());
			return PackageHeader;
		}
	}
#endif

	return PackageHeader;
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
	OffsetTable = FPackageOffsetTable();
#endif
}
