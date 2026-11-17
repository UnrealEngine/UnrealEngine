// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "IO/IoContainerId.h"
#include "IO/IoStatus.h"
#include "IO/PackageId.h"
#include "Misc/EnumClassFlags.h"
#include "Serialization/MappedName.h"
#include "UObject/NameBatchSerialization.h"

class FArchive;
class FIoChunkId;
struct FShaderHash;

/**
 * Package store entry array view.
 */
template<typename T>
class TFilePackageStoreEntryCArrayView
{
	const uint32 ArrayNum = 0;
	const uint32 OffsetToDataFromThis = 0;

public:
	inline uint32 Num() const { return ArrayNum; }

	inline const T* Data() const { return (T*)((char*)this + OffsetToDataFromThis); }
	inline T* Data() { return (T*)((char*)this + OffsetToDataFromThis); }

	inline const T* begin() const { return Data(); }
	inline T* begin() { return Data(); }

	inline const T* end() const { return Data() + ArrayNum; }
	inline T* end() { return Data() + ArrayNum; }

	inline const T& operator[](uint32 Index) const { return Data()[Index]; }
	inline T& operator[](uint32 Index) { return Data()[Index]; }
};

/**
 * File based package store entry
 */
struct FFilePackageStoreEntry
{
	TFilePackageStoreEntryCArrayView<FPackageId> ImportedPackages;
	TFilePackageStoreEntryCArrayView<FShaderHash> ShaderMapHashes;
};

struct FIoContainerHeaderPackageRedirect
{
	FPackageId SourcePackageId;
	FPackageId TargetPackageId;
	FMappedName SourcePackageName;

	CORE_API friend FArchive& operator<<(FArchive& Ar, FIoContainerHeaderPackageRedirect& PackageRedirect);
};

struct FIoContainerHeaderLocalizedPackage
{
	FPackageId SourcePackageId;
	FMappedName SourcePackageName;

	CORE_API friend FArchive& operator<<(FArchive& Ar, FIoContainerHeaderLocalizedPackage& LocalizedPackage);
};

struct FFilePackageStoreEntrySoftReferences
{
	TFilePackageStoreEntryCArrayView<uint32> Indices;
};

struct FIoContainerHeaderReferenceGraph
{
	CORE_API void Empty();

	// Deduplicated list of referenced package IDs for all entries in the graph.
	TArray<FPackageId> PackageIds;
	// Indices into the package ID list for all entries in the graph serialized as array views.
	TArray<uint8> PackageIndices; 

	CORE_API friend FArchive& operator<<(FArchive& Ar, FIoContainerHeaderReferenceGraph& ReferenceGraph);
};

struct FIoContainerHeaderSoftPackageReferences : FIoContainerHeaderReferenceGraph
{
	CORE_API void Empty();

	// Flag indicating whether any soft package references exists.
	bool bContainsSoftPackageReferences = false;

	// Transient flag indicating that the soft package references were loaded at runtime
	bool bLoadedSoftPackageReferences = false;

	CORE_API friend FArchive& operator<<(FArchive& Ar, FIoContainerHeaderSoftPackageReferences& SoftPackageReferences);
};

/**
 * Nominal container constituents that have a package ID but no UPackage body (no store entry and no export bundle data
 * chunk), consisting only of soft package references. These reference-only packages enable arbitrary identities (e.g.
 * Verse paths) to participate in the dependency graph without requiring an entire package header per such identity.
 */
struct FIoContainerHeaderRefOnlyPackages
{
	CORE_API void Empty();

	/** Sorted list of reference-only package IDs. */
	TArray<FPackageId> PackageIds;

	/**
	 * Soft package references for all reference-only packages, indexed in the same order as PackageIds.
	 * Exists if and only if FIoContainerHeader::SoftPackageReferences.bContainsSoftPackageReferences.
	 * Serialized with the deferred soft package references, see FIoContainerHeader::SerializeSoftPackageReferences.
	 */
	FIoContainerHeaderReferenceGraph SoftPackageReferences;
};

struct FIoContainerHeaderSerialInfo
{
	int64 Offset = -1;
	int64 Size = -1;

	CORE_API friend FArchive& operator<<(FArchive& Ar, FIoContainerHeaderSerialInfo& SerialInfo);
};

enum class EIoContainerHeaderPatchFlags : uint8
{
	None	= 0,
	Deleted	= (1 << 0)
};
ENUM_CLASS_FLAGS(EIoContainerHeaderPatchFlags);

enum class EIoContainerHeaderVersion : uint32
{
	Initial = 0,
	LocalizedPackages = 1,
	OptionalSegmentPackages = 2,
	NoExportInfo = 3,
	SoftPackageReferences = 4,
	SoftPackageReferencesOffset = 5,
	RefOnlyPackages = 6,

	LatestPlusOne,
	Latest = LatestPlusOne - 1
};

struct FIoContainerHeader
{
	enum
	{
		Signature = 0x496f436e
	};

	FIoContainerId ContainerId;
	TArray<FPackageId> PackageIds;
	TArray<uint8> StoreEntries; //FPackageStoreEntry[PackageIds.Num()]
	TArray<FPackageId> OptionalSegmentPackageIds;
	TArray<uint8> OptionalSegmentStoreEntries; //FPackageStoreEntry[OptionalSegmentPackageIds.Num()]
	TArray<FDisplayNameEntryId> RedirectsNameMap;
	TArray<FIoContainerHeaderLocalizedPackage> LocalizedPackages;
	TArray<FIoContainerHeaderPackageRedirect> PackageRedirects;
	FIoContainerHeaderSerialInfo SoftPackageReferencesSerialInfo;
	FIoContainerHeaderSoftPackageReferences SoftPackageReferences;
	FIoContainerHeaderRefOnlyPackages RefOnlyPackages;
	TArray<EIoContainerHeaderPatchFlags> PatchFlags; //Transient, EIoContainerHeaderPatchFlags[PackageIds.Num()]

	CORE_API friend FArchive& operator<<(FArchive& Ar, FIoContainerHeader& ContainerHeader);

	/**
	 * Serializes the deferred soft package references located at SoftPackageReferencesSerialInfo, i.e. the soft package
	 * references followed by the reference-only package soft package references.
	 */
	CORE_API void SerializeSoftPackageReferences(FArchive& Ar);

	[[nodiscard]] static CORE_API TIoStatusOr<FIoContainerHeader> Trim(const FIoContainerHeader& Header, TConstArrayView<FPackageId> ToKeep);
	[[nodiscard]] static CORE_API FIoContainerHeader CreatePatch(const FIoContainerId& ContainerId, TConstArrayView<FIoChunkId> DeletedChunkIds);
};
