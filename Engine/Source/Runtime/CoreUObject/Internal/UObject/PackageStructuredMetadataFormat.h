// Copyright Epic Games, Inc. All Rights Reserved.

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

/** Readers log corrupt data here; tests that read corrupt data on purpose can scope its verbosity. */
COREUOBJECT_API DECLARE_LOG_CATEGORY_EXTERN(LogPackageStructuredMetadata, Log, All);

/**
 * On-disk format of the package structured metadata (see UObject/PackageStructuredMetadata.h for the producer and consumer API). Used by
 * SavePackage to write it and by engine tools that inspect it; consumers read through UE::PackageStructuredMetadata::FReader instead.
 *
 * Layout, located by the SpotName ("stmd") row of the package offset table (FPackageOffsetTable, written after the summary when
 * save.PackageOffsetTableEnabled is on). A package without that row has no section:
 *
 *   int64   TotalSize                index + payload blob, in bytes; first, so a reader can skip the section without parsing it
 *   int32   Version                  IndexVersion, the layout of the index; readers reject versions they do not know
 *   int32   Count
 *   Count x {
 *     int32   ObjectIndex            FPackageIndex of the contributing export
 *     int32   StructIndex            FPackageIndex of the payload's UScriptStruct, always an import (payload structs are native)
 *     int64   PayloadOffset          relative to the first byte after the index
 *     int32   PayloadSize
 *   }
 *   payload blob                     payloads back to back
 *
 * Each payload is the struct serialized with UScriptStruct::SerializeItem, as tagged properties. Hard object references
 * (TObjectPtr, raw UObject*) are FPackageIndex values into the package's import and export tables. Soft references (FSoftObjectPath,
 * TSoftObjectPtr, TSoftClassPtr) and weak references (TWeakObjectPtr, stored as the object's path) are int32 indices into the
 * package's soft object path table, INDEX_NONE for null, so tools that patch the header (e.g. on relocation) also patch them. Lazy
 * references are their object GUID, as in exports. Names, including property tag names, are an int32 index into the package's name
 * map followed by an int32 instance number, as in exports. As with export names, header patching does not know what a payload name
 * means and only reaches it through the name map: a patch that renames a name map entry in place renames every name using it, and a
 * patch that appends the new name instead (because the header still uses the old one) leaves payload names reading the old one.
 * A payload must therefore hold anything a relocation can rename (object and package paths) as a hard or soft reference, not as a
 * name. Payloads carry no version data of their own: readers take the UE, licensee and engine versions and the custom version
 * container from the package summary. A payload may only use custom versions the package's exports already use: SavePackage leaves
 * out, with an ensure, a payload that needs any other.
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
	/** Offset of the payload relative to FIndex::BlobStart. */
	int64 PayloadOffset = 0;
	/** Size of the payload in bytes. */
	int32 PayloadSize = 0;
};

/**
 * The parsed index plus what ReadPayload needs to locate, version and resolve payloads. Only TotalSize and Entries are on disk.
 * Readers set Summary, the tables and PackageName; without tables the index is still valid but paths are unavailable and payload
 * object references read as null.
 */
struct FIndex
{
	int64 TotalSize = 0;
	TArray<FEntry> Entries;

	/** Absolute archive position of the first byte after the index. Set by ReadIndexAt. */
	int64 BlobStart = 0;
	/** Summary the section was read from; provides versions for payload readers. Must outlive this index. Set by ReadIndex. */
	const FPackageFileSummary* Summary = nullptr;
	/** Import and export tables the entries and payload references point into. The arrays viewed must outlive this index. */
	TConstArrayView<FObjectImport> ImportMap;
	TConstArrayView<FObjectExport> ExportMap;
	/** The package's soft object path table, which soft and weak payload references index. Must outlive this index. */
	TConstArrayView<FSoftObjectPath> SoftObjectPaths;
	/** The package's name map, which payload names index. Payloads cannot be read without it. Must outlive this index. */
	TConstArrayView<FName> Names;
	/** Long name of the package that owns the exports, the root of every export path. */
	FName PackageName;

	void SetTables(const FLinkerTables& Tables)
	{
		ImportMap = Tables.ImportMap;
		ExportMap = Tables.ExportMap;
	}

	/** A package with section entries always has exports, so empty export tables mean none were set. */
	bool HasTables() const
	{
		return !ExportMap.IsEmpty();
	}

	/** Full path of a table entry, e.g. "/Game/Map.Map:PersistentLevel.Actor" or "/Script/Engine.Transform". Empty without tables or for a bad index. */
	COREUOBJECT_API FString GetObjectPathName(FPackageIndex Index) const;
	/** Path of the entry's export relative to its package, as UObject::GetPathName(Package) writes it, e.g. "MyAsset" or "MyAsset:SubObject". */
	COREUOBJECT_API FString GetObjectPathWithoutPackageName(const FEntry& Entry) const;
	/** Path of the entry's UScriptStruct, e.g. "/Script/Engine.Transform". */
	COREUOBJECT_API FString GetStructPath(const FEntry& Entry) const;

	/** Finds the entry for the given export path and struct through the tables; there is at most one. Compares struct paths as written; redirects are not applied. */
	COREUOBJECT_API const FEntry* Find(FStringView InObjectPathWithoutPackageName, const UScriptStruct* Struct) const;
	/** Finds the entry for the given table indices. */
	COREUOBJECT_API const FEntry* Find(FPackageIndex ObjectIndex, FPackageIndex StructIndex) const;
};

/**
 * Accumulates payloads while a package is being saved. Owned by the harvested realm of the file it is written into; also usable
 * directly by tests and tools.
 * Add() copies the struct; the payloads are serialized by Build() once the objects they reference have table indices.
 */
class FBuilder
{
public:
	struct FPending
	{
		/** The contributing export. */
		const UObject* Object = nullptr;
		/** Type of Value; non-const because FArchive serialization takes non-const objects. */
		UScriptStruct* Struct = nullptr;
		/** Copy of the struct instance added. */
		FInstancedStruct Value;
	};

	/** Maps an object to its package index. A null index drops the entry, silently for the contributing object, with an ensure for a referenced one. */
	using FMapObject = TFunctionRef<FPackageIndex(const UObject*)>;
	/** Maps a non-null soft object path to its index in the package's soft object path table; INDEX_NONE drops the entry with an ensure. */
	using FMapSoftObjectPath = TFunctionRef<int32(const FSoftObjectPath&)>;
	/** Maps a name to its index in the package's name map; INDEX_NONE drops the entry with an ensure. */
	using FMapName = TFunctionRef<int32(FName)>;

	/** The path a payload saves for a soft reference: redirected the way exports' soft paths are (FSoftObjectPath::PreSavePath). */
	static COREUOBJECT_API FSoftObjectPath GetSavedPath(const FSoftObjectPath& Path);
	/** The path a payload saves for a weak reference: the object's, or null for no object or one in the transient package. */
	static COREUOBJECT_API FSoftObjectPath GetSavedPath(const FWeakObjectPtr& WeakObject);

	/**
	 * Records a copy of Struct for Object. Object must be an export of the package being saved for the entry to survive Build().
	 * Returns false, with an ensure, if Struct is not native, has a native Serialize, or was already added for Object, and without one
	 * if Struct has no struct or memory.
	 */
	COREUOBJECT_API bool Add(const UObject* Object, FConstStructView Struct);

	bool IsEmpty() const
	{
		return Pending.IsEmpty();
	}

	int32 Num() const
	{
		return Pending.Num();
	}

	/** The entries added so far. SavePackage harvests them; mutable so their payloads can be serialized. */
	TArrayView<FPending> GetPending()
	{
		return Pending;
	}

	/** Drops a pending entry, e.g. one SavePackage rejects while harvesting. Invalidates views from GetPending. */
	void RemovePending(int32 PendingIndex)
	{
		Pending.RemoveAt(PendingIndex);
	}

	/**
	 * Resolves every pending entry's object and struct to package indices and serializes the payloads, with object references
	 * mapped the same way, soft and weak references mapped to soft object path table indices and names to name map indices. Entries are ordered by export
	 * index, keeping the order they were added within an export. Entries whose object is not an export, or whose struct is not an
	 * import, are dropped. So is, with an ensure, a payload with a reference or name the mappings do not have, or with a custom
	 * version AllowedCustomVersions does not have, when given. Returns the number of entries kept. Call once, before WriteTo.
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

	/** Custom versions used by the payloads Build kept. */
	const FCustomVersionContainer& GetCustomVersions() const
	{
		return PayloadCustomVersions;
	}

	/** Writes the index then the payload blob at Ar.Tell(). Returns the section start offset, or 0 without writing if Build kept nothing. */
	COREUOBJECT_API int64 WriteTo(FArchive& Ar);

private:
	TArray<FPending> Pending;
	TArray<uint8> PayloadBuffer;
	FCustomVersionContainer PayloadCustomVersions;
	FIndex Index;
};

/**
 * The parts of an opened package FReader reads from. Everything pointed at must outlive the FReader opened on it. FReader::Open(FLinkerLoad&)
 * and OpenReader(FPackageReader&, ...) fill one; engine code with other sources (tests, tools) can too.
 */
struct FPackageSource
{
	/** Archive over the package file. The reader seeks in it. */
	FArchive* Archive = nullptr;
	const FPackageFileSummary* Summary = nullptr;
	const FPackageOffsetTable* OffsetTable = nullptr;
	/** The package's import and export tables; object paths and payload references resolve through them. */
	TConstArrayView<FObjectImport> ImportMap;
	TConstArrayView<FObjectExport> ExportMap;
	/** The package's soft object path table; soft and weak payload references resolve through it. */
	TConstArrayView<FSoftObjectPath> SoftObjectPaths;
	/** The package's name map; payload names resolve through it. */
	TConstArrayView<FName> Names;
	/** Long name of the package, the root of every export path. */
	FName PackageName;
};

/** FourCC of the section's row in the package offset table. SavePackage opens a span under this name around the section. */
inline const FPackageOffsetTable::FFourCc SpotName("stmd");

/** Version of the index layout written by WriteIndex. Payloads are versioned by the package summary, not by this. */
inline constexpr int32 IndexVersion = 1;

/** Serializes TotalSize, Version, Count and the entries at Ar.Tell(). Shared with tools that relocate the section. */
COREUOBJECT_API void WriteIndex(FArchive& Ar, const FIndex& Index);

/** Size in bytes that WriteIndex would produce for this index. */
COREUOBJECT_API int64 ComputeIndexSize(const FIndex& Index);

/** Seeks to SectionOffset and parses the index, validating counts and payload ranges. Sets OutIndex.BlobStart. */
COREUOBJECT_API bool ReadIndexAt(FArchive& Ar, int64 SectionOffset, FIndex& OutIndex);

/**
 * Reads the index located by the SpotName row of Table. Returns true with no entries when there is no such row; false when the
 * row exists but the index is corrupt or its TotalSize disagrees with the row. Resets OutIndex; set the tables and PackageName after.
 */
COREUOBJECT_API bool ReadIndex(FArchive& Ar, const FPackageFileSummary& Summary, const FPackageOffsetTable& Table, FIndex& OutIndex);

/** Applies struct redirects then finds the native struct. Returns null if the struct no longer exists. */
COREUOBJECT_API UScriptStruct* ResolveStruct(const FString& StructPath);

/** Reads one payload into a new instance of its struct. Returns false if the struct is unknown or the data is corrupt. */
COREUOBJECT_API bool ReadPayload(FArchive& Ar, const FIndex& Index, const FEntry& Entry, FInstancedStruct& OutStruct,
	const FReadPayloadOptions& Options = FReadPayloadOptions());

/** Reads one payload into existing memory of exactly ExpectedStruct. Returns false on struct mismatch or corrupt data. */
COREUOBJECT_API bool ReadPayload(FArchive& Ar, const FIndex& Index, const FEntry& Entry, const UScriptStruct* ExpectedStruct, void* OutMemory,
	const FReadPayloadOptions& Options = FReadPayloadOptions());

template <typename T>
bool ReadPayload(FArchive& Ar, const FIndex& Index, const FEntry& Entry, T& OutValue, const FReadPayloadOptions& Options = FReadPayloadOptions())
{
	return ReadPayload(Ar, Index, Entry, TBaseStructure<T>::Get(), &OutValue, Options);
}

} // namespace UE::PackageStructuredMetadata
