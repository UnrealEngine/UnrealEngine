// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "IO/IoBuffer.h"
#include "IO/IoContainerId.h"
#include "IO/IoStatus.h"
#include "IO/PackageId.h"
#include "Misc/EnumClassFlags.h"
#include "Serialization/MappedName.h"
#include "Templates/UnrealTemplate.h"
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
	AlignedArrays = 7,

	LatestPlusOne,
	Latest = LatestPlusOne - 1
};

/** Why a container header was not read in place */
enum class EIoContainerHeaderInPlaceFallback : uint32
{
	None			= 0,
	Encrypted		= 1 << 0,
	EncodedBlocks	= 1 << 1,
	NotMapped		= 1 << 2,
	HashMismatch	= 1 << 3,
	Format			= 1 << 4,
	LoadFailed		= 1 << 5,
	Corrupt			= 1 << 6,
};
ENUM_CLASS_FLAGS(EIoContainerHeaderInPlaceFallback);

enum class EIoContainerHeaderReadOptions : uint8
{
	None						= 0,
	ReadSoftPackageReferences	= 1 << 0,
};
ENUM_CLASS_FLAGS(EIoContainerHeaderReadOptions);

struct FIoContainerHeaderView;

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
	/** Transient, the version operator<< last read or wrote. Selects the layout of the deferred soft package references. */
	EIoContainerHeaderVersion SerializedVersion = EIoContainerHeaderVersion::Latest;

	CORE_API friend FArchive& operator<<(FArchive& Ar, FIoContainerHeader& ContainerHeader);

	/**
	 * Serializes the deferred soft package references located at SoftPackageReferencesSerialInfo, i.e. the soft package
	 * references followed by the reference-only package soft package references.
	 */
	CORE_API void SerializeSoftPackageReferences(FArchive& Ar);

	[[nodiscard]] static CORE_API TIoStatusOr<FIoContainerHeader> Trim(const FIoContainerHeader& Header, TConstArrayView<FPackageId> ToKeep);
	[[nodiscard]] static CORE_API FIoContainerHeader CreatePatch(const FIoContainerId& ContainerId, TConstArrayView<FIoChunkId> DeletedChunkIds);

	/** Unchecked, so PackageIds may be unsorted. Survives moving the header, not destroying it or changing its arrays. */
	[[nodiscard]] CORE_API FIoContainerHeaderView AsView() const;
};

enum class EIoContainerHeaderStorageType : uint8
{
	Empty = 0,
	Deserialized,
	InPlace
};

/**
 * Owns what an FIoContainerHeaderView points into
 */
class FIoContainerHeaderStorage
{
public:
	FIoContainerHeaderStorage() = default;

	explicit FIoContainerHeaderStorage(FIoContainerHeader&& InHeader)
		: Header(MoveTemp(InHeader))
		, StorageType(EIoContainerHeaderStorageType::Deserialized)
	{
	}

	/** For FIoContainerHeaderView::Read: InHeader holds only the tables not read in place. */
	FIoContainerHeaderStorage(FIoBuffer InRawHeader, FIoContainerHeader&& InHeader)
		: RawHeader(MoveTemp(InRawHeader))
		, Header(MoveTemp(InHeader))
		, StorageType(EIoContainerHeaderStorageType::InPlace)
	{
	}

	FIoContainerHeaderStorage(FIoContainerHeaderStorage&&) = default;
	FIoContainerHeaderStorage& operator=(FIoContainerHeaderStorage&&) = default;

	FIoContainerHeaderStorage(const FIoContainerHeaderStorage&) = delete;
	FIoContainerHeaderStorage& operator=(const FIoContainerHeaderStorage&) = delete;

	EIoContainerHeaderStorageType GetStorageType() const
	{
		return StorageType;
	}

private:
	FIoBuffer						RawHeader;
	FIoContainerHeader				Header;
	EIoContainerHeaderStorageType	StorageType = EIoContainerHeaderStorageType::Empty;
};

/** Reference-only packages of a container header, see FIoContainerHeaderRefOnlyPackages. */
struct FIoContainerHeaderRefOnlyView
{
	/** Strictly increasing from AlignedArrays on */
	TConstArrayView<FPackageId>								PackageIds;
	TConstArrayView<FPackageId>								SoftPackageIds;
	/** [PackageIds.Num()], or empty if absent or not read */
	TConstArrayView<FFilePackageStoreEntrySoftReferences>	SoftReferences;
};

/** Package tables of a container header, valid while the storage filled by Read or the header passed to AsView is. */
struct FIoContainerHeaderView
{
	FIoContainerId											ContainerId;
	TConstArrayView<FPackageId>								PackageIds;
	/** [PackageIds.Num()] */
	TConstArrayView<FFilePackageStoreEntry>					StoreEntries;
	/** Packages with a manual optional segment, only set in the header of an optional segment (.o) container */
	TConstArrayView<FPackageId>								OptionalSegmentPackageIds;
	/** [OptionalSegmentPackageIds.Num()], the imports of each optional segment */
	TConstArrayView<FFilePackageStoreEntry>					OptionalSegmentStoreEntries;
	TConstArrayView<FPackageId>								SoftPackageIds;
	/** [PackageIds.Num()], or empty if absent or not read */
	TConstArrayView<FFilePackageStoreEntrySoftReferences>	SoftReferences;
	TConstArrayView<FDisplayNameEntryId>					RedirectsNameMap;
	TConstArrayView<FIoContainerHeaderLocalizedPackage>		LocalizedPackages;
	TConstArrayView<FIoContainerHeaderPackageRedirect>		PackageRedirects;
	/** Filled by AsView only: Read returns InvalidParameter for headers with reference-only packages */
	FIoContainerHeaderRefOnlyView							RefOnlyPackages;

	/**
	 * Reads an AlignedArrays or later header without copying its package tables, and validates them for lookups.
	 * RawHeader must be 8 byte aligned, and wrapped bytes must outlive OutStorage. The outputs are unchanged on failure.
	 * @return InvalidParameter if the header cannot be read in place, CorruptToc if it is malformed.
	 */
	[[nodiscard]] static CORE_API FIoStatus Read(
		FIoBuffer RawHeader,
		EIoContainerHeaderReadOptions Options,
		FIoContainerHeaderView& OutView,
		FIoContainerHeaderStorage& OutStorage);
};
