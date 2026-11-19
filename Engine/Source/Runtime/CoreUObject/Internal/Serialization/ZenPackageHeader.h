// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "IO/PackageId.h"
#include "Memory/MemoryFwd.h"
#include "Serialization/AsyncLoading2.h"
#include "Serialization/MappedName.h"
#include "UObject/NameTypes.h"
#include "UObject/PackageOffsetTableBuilder.h"

struct FZenPackageHeader
{
	TOptional<FZenPackageVersioningInfo> VersioningInfo;
	FNameMap NameMap;
	FName PackageName;
	uint32 ExportCount = 0; // Need to keep this count around after ExportMap is cleared
	/**
	 * True if the bulkdata lookup table and the inline bulkdata payloads follow the export data. This is the case for
	 * all unversioned packages and for versioned packages from EZenPackageVersion::InlineBulkDataSection.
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
	// Empty when the package has no offset table; spans are offsets in the whole chunk
	FPackageOffsetTable OffsetTable;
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
