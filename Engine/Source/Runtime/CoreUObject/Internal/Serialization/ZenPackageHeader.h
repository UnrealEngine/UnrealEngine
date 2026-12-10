// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "IO/PackageId.h"
#include "Memory/MemoryFwd.h"
#include "Serialization/AsyncLoading2.h"
#include "Serialization/MappedName.h"
#include "UObject/NameTypes.h"
#include "UObject/PackageOffsetTable.h"

#if WITH_OFFSET_TABLE
/**
 * The rows of the Zen package chunk's offset table, in the order the chunk lays out their spans. All of them are in the
 * header except the bulkdata lookup table and the inline bulkdata payloads, which follow the export data.
 */
enum class EZenPackageRow : uint8
{
	Versioning,
	NameMap,
	ImportedPublicExportHashes,
	ImportMap,
	ExportMap,
	CellImportMap,
	CellExportMap,
	ExportBundleEntries,
	DependencyBundleHeaders,
	DependencyBundleEntries,
	ImportedPackageNames,
	BulkDataLookupTable,
	InlineBulkData,
	Count
};
#endif

struct FZenPackageHeader
{
	TOptional<FZenPackageVersioningInfo> VersioningInfo;
	FNameMap NameMap;
	FName PackageName;
	uint32 ExportCount = 0; // Need to keep this count around after ExportMap is cleared
	/**
	 * True if the bulkdata lookup table and the inline bulkdata payloads follow the export data. This is the case for
	 * all unversioned packages and for versioned packages from EZenPackageVersion::InlineBulkDataSection, and for
	 * every package with WITH_OFFSET_TABLE.
	 */
	bool bHasInlineBulkDataSection = false;

	// Backed by IoBuffer
	const FZenPackageSummary* PackageSummary = nullptr;
	TArrayView<const uint64> ImportedPublicExportHashes;
	TArrayView<const FPackageObjectIndex> ImportMap;
	TArrayView<const FExportMapEntry> ExportMap;
	TArrayView<const FPackageObjectIndex> CellImportMap;
	TArrayView<const FCellExportMapEntry> CellExportMap;
	TArrayView<const FZenBulkDataLookupTableEntry> BulkDataLookupTable;
	TArrayView<const FExportBundleEntry> ExportBundleEntries;
	TArrayView<const FDependencyBundleHeader> DependencyBundleHeaders;
	TArrayView<const FDependencyBundleEntry> DependencyBundleEntries;

	TArray<FName> ImportedPackageNames;

#if WITH_OFFSET_TABLE
	/** The primary block at sizeof(FZenPackageSummary), read in place; spans are offsets in the whole chunk */
	FPackageOffsetTableView OffsetTable;

	COREUOBJECT_API static FPackageOffsetTable::FFourCc GetRowFourCc(EZenPackageRow Row);
	/** False for the rows a header leaves out when it has nothing for them: the versioning info, the cell maps, the bulkdata lookup table and the inline bulkdata payloads */
	COREUOBJECT_API static bool IsRowRequired(EZenPackageRow Row);
#endif

	/**
	 * Creates a view of the header in Memory, which must hold either the whole package chunk or exactly HeaderSize
	 * bytes. With an inline bulkdata section the lookup table follows the export data, so a view of only the header
	 * has an empty BulkDataLookupTable.
	 */
	COREUOBJECT_API static FZenPackageHeader MakeView(FMemoryView Memory);
	COREUOBJECT_API static FZenPackageHeader MakeView(FMemoryView Memory, FString& OutError);
	COREUOBJECT_API void Reset();
};
