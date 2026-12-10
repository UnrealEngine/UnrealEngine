// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Logging/LogMacros.h"
#include "Serialization/CustomVersion.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"
#include "UObject/Linker.h"
#include "UObject/ObjectResource.h"
#include "UObject/PackageOffsetTable.h"
#include "UObject/PackageStructuredMetadata.h"

class FArchive;
class UObject;
class UPackage;
class UScriptStruct;
struct FPackageFileSummary;
struct FSoftObjectPath;
struct FWeakObjectPtr;

/** Readers log corrupt data here, and FBuilder::Build the entries it leaves out (the save's own checks log to LogSavePackage). */
COREUOBJECT_API DECLARE_LOG_CATEGORY_EXTERN(LogPackageStructuredMetadata, Log, All);

/**
 * On-disk format of the package structured metadata; consumers read it through UE::PackageStructuredMetadata::FReader.
 * Located by the SpotName row of the package offset table:
 *
 *   int64   TotalSize                index + payload blob, in bytes
 *   int32   Version                  IndexVersion
 *   int32   Count
 *   Count x {
 *     int32   ObjectIndex            FPackageIndex of the contributing export
 *     int32   StructIndex            FPackageIndex of the payload's UScriptStruct (an import)
 *     int64   PayloadOffset          relative to the first byte after the index
 *     int32   PayloadSize
 *   }
 *   payload blob
 *
 * Payloads are serialized like export structs, versioned by the package summary. Hard references are package indices, soft and weak
 * references soft object path table indices, names name map indices. Header patching does not follow names: relocatable paths must
 * be references.
 */
namespace UE::PackageStructuredMetadata
{

/** One payload in the section. */
struct FEntry
{
	/** The contributing export. */
	FPackageIndex ObjectIndex;
	/** The payload's UScriptStruct. */
	FPackageIndex StructIndex;
	/** Relative to FIndex::BlobStart. */
	int64 PayloadOffset = 0;
	int32 PayloadSize = 0;
};

/** The parsed index and what payloads resolve through. Only TotalSize and Entries are on disk; the views must outlive the index. */
struct FIndex
{
	int64 TotalSize = 0;
	TArray<FEntry> Entries;

	/** Archive position of the first byte after the index. */
	int64 BlobStart = 0;
	/** Provides the payload versions. */
	const FPackageFileSummary* Summary = nullptr;
	/** The package's tables, which entries and payloads index. */
	TConstArrayView<FObjectImport> ImportMap;
	TConstArrayView<FObjectExport> ExportMap;
	TConstArrayView<FSoftObjectPath> SoftObjectPaths;
	TConstArrayView<FName> Names;
	/** Root of export paths. */
	FName PackageName;

	void SetTables(const FLinkerTables& Tables)
	{
		ImportMap = Tables.ImportMap;
		ExportMap = Tables.ExportMap;
	}

	/** A package with entries has exports, so empty export tables mean none were set. */
	bool HasTables() const
	{
		return !ExportMap.IsEmpty();
	}

	/** Full path of a table entry; empty for a bad index or without tables. */
	COREUOBJECT_API FString GetObjectPathName(FPackageIndex Index) const;
	/** Path of the entry's struct. */
	COREUOBJECT_API FString GetStructPath(const FEntry& Entry) const;

};

/** Collects payloads during a save; Build serializes them once the objects they reference have table indices. */
class FBuilder
{
public:
	struct FPending
	{
		/** The contributing export. */
		const UObject* Object = nullptr;
		/** Non-const for serialization. */
		UScriptStruct* Struct = nullptr;
		/** Copy of the struct added. */
		FInstancedStruct Value;
	};

	/** Package index of an object; null drops the entry. */
	using FMapObject = TFunctionRef<FPackageIndex(const UObject*)>;
	/** Soft object path table index; INDEX_NONE drops the entry. */
	using FMapSoftObjectPath = TFunctionRef<int32(const FSoftObjectPath&)>;
	/** Name map index; INDEX_NONE drops the entry. */
	using FMapName = TFunctionRef<int32(FName)>;

	/** A soft path as payloads save it: redirected like export soft paths. */
	static COREUOBJECT_API FSoftObjectPath GetSavedPath(const FSoftObjectPath& Path);
	/** A weak reference as payloads save it: the object's path, null for a transient object. */
	static COREUOBJECT_API FSoftObjectPath GetSavedPath(const FWeakObjectPtr& WeakObject);

	/** Copies Struct for Object, an export of the saved package. False, with an ensure, for an unsupported or duplicate struct. */
	COREUOBJECT_API bool Add(const UObject* Object, FConstStructView Struct);

	bool IsEmpty() const
	{
		return Pending.IsEmpty();
	}

	int32 Num() const
	{
		return Pending.Num();
	}

	/** Mutable so SavePackage can serialize the payloads. */
	TArrayView<FPending> GetPending()
	{
		return Pending;
	}

	/** Invalidates views from GetPending. */
	void RemovePending(int32 PendingIndex)
	{
		Pending.RemoveAt(PendingIndex);
	}

	/**
	 * Serializes the payloads in export order; returns how many are kept. Drops, with a warning, entries whose object is not an export or
	 * whose struct is not an import and, with an ensure, payloads with an unmapped reference or name, or a custom version not in
	 * AllowedCustomVersions. Call once, before WriteTo.
	 */
	COREUOBJECT_API int32 Build(FMapObject MapObject, FMapSoftObjectPath MapSoftObjectPath, FMapName MapName,
		const FCustomVersionContainer* AllowedCustomVersions = nullptr);

	/** Number of entries Build kept. */
	int32 NumBuilt() const
	{
		return Index.Entries.Num();
	}

	/** Payload bytes produced by Build. */
	int64 GetPayloadBytes() const
	{
		return PayloadBuffer.Num();
	}

	/** Custom versions the kept payloads use. */
	const FCustomVersionContainer& GetCustomVersions() const
	{
		return PayloadCustomVersions;
	}

	/** Writes the section at Ar.Tell(); returns its offset, or 0 if Build kept nothing. */
	COREUOBJECT_API int64 WriteTo(FArchive& Ar);

private:
	TArray<FPending> Pending;
	TArray<uint8> PayloadBuffer;
	FCustomVersionContainer PayloadCustomVersions;
	FIndex Index;
};

/** The parts of an opened package FReader reads; they must outlive the reader. Given tables include the soft object paths. */
struct FPackageSource
{
	/** The reader seeks in it. */
	FArchive* Archive = nullptr;
	const FPackageFileSummary* Summary = nullptr;
	const FPackageOffsetTable* OffsetTable = nullptr;
	TConstArrayView<FObjectImport> ImportMap;
	TConstArrayView<FObjectExport> ExportMap;
	TConstArrayView<FSoftObjectPath> SoftObjectPaths;
	TConstArrayView<FName> Names;
	/** Root of export paths; required to read entries. */
	FName PackageName;
};

/** FourCC of the section's row in the package offset table. */
inline const FPackageOffsetTable::FFourCc SpotName("stmd");

/** Version of the index layout. */
inline constexpr int32 IndexVersion = 1;

/** Writes the index at Ar.Tell(). */
COREUOBJECT_API void WriteIndex(FArchive& Ar, const FIndex& Index);

/** Size WriteIndex would write. */
COREUOBJECT_API int64 ComputeIndexSize(const FIndex& Index);

/** Parses the index at SectionOffset and sets OutIndex.BlobStart. */
COREUOBJECT_API bool ReadIndexAt(FArchive& Ar, int64 SectionOffset, FIndex& OutIndex);

/** Reads the index Table's SpotName row locates: true with no entries without the row, false if corrupt. Set the tables after. */
COREUOBJECT_API bool ReadIndex(FArchive& Ar, const FPackageFileSummary& Summary, const FPackageOffsetTable& Table, FIndex& OutIndex);

/** The struct StructPath names, after redirects; null if it no longer exists. */
COREUOBJECT_API UScriptStruct* ResolveStruct(const FString& StructPath);

/** Reads a payload into a new instance of its struct; false if unknown or corrupt. OutUnresolvedObjectPaths gets references not in memory. */
COREUOBJECT_API bool ReadPayload(FArchive& Ar, const FIndex& Index, const FEntry& Entry, FInstancedStruct& OutStruct,
	TArray<FSoftObjectPath>* OutUnresolvedObjectPaths = nullptr);

/** Reads a payload into OutMemory, an ExpectedStruct; properties the payload lacks keep their values. */
COREUOBJECT_API bool ReadPayload(FArchive& Ar, const FIndex& Index, const FEntry& Entry, const UScriptStruct* ExpectedStruct, void* OutMemory,
	TArray<FSoftObjectPath>* OutUnresolvedObjectPaths = nullptr);

template <typename T>
bool ReadPayload(FArchive& Ar, const FIndex& Index, const FEntry& Entry, T& OutValue, TArray<FSoftObjectPath>* OutUnresolvedObjectPaths = nullptr)
{
	return ReadPayload(Ar, Index, Entry, TBaseStructure<T>::Get(), &OutValue, OutUnresolvedObjectPaths);
}

} // namespace UE::PackageStructuredMetadata
