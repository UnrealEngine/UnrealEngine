// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/PackageReader.h"
#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "IO/IoBuffer.h"
#include "Misc/Optional.h"
#include "Serialization/ZenPackageHeader.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"

class FIoChunkId;

namespace UE::Cook
{

/**
 * Reads the header of a cooked package in the Zen package format, without loading the package. The header is read
 * either from an IoStore container or from memory provided by the caller. Provides a subset of the queries of
 * FPackageReader, which reads packages stored as files.
 */
class FPackageReaderZen
{
public:
	FPackageReaderZen();
	~FPackageReaderZen();

	/**
	 * Reads the package's header from the IoDispatcher. Returns false if the package is not in an IoStore container or
	 * its header is invalid.
	 */
	bool OpenPackageFile(FStringView LongPackageName, FString* OutErrorMessage = nullptr);
	/**
	 * Reads the package's header from InData, which must remain valid for the lifetime of the reader. InData can hold
	 * the entire package or exactly its header (HeaderSize bytes). Returns false if the header is invalid.
	 */
	bool OpenPackageFile(const uint8* InData, int64 InSize, FStringView LongPackageName = FStringView(),
		FString* OutErrorMessage = nullptr);

	/** Returns the LongPackageName passed to OpenPackageFile if provided, otherwise the name stored in the header. */
	FString GetLongPackageName() const;

	/** Returns the header that was read by OpenPackageFile. */
	const FZenPackageHeader& GetPackageHeader() const;
	/** Returns the bytes the header was read from. */
	const uint8* GetData() const;
	int64 GetSize() const;

	/**
	 * Returns the object path of each export, indexed by export index; constructed on first call. An outer that can
	 * not be resolved within the package (an import, an invalid export, or a cycle) is replaced in the path by a
	 * placeholder top-level object such as <UnknownImportInOtherPackage>.
	 */
	const TArray<FSoftObjectPath>& GetExportPaths();

	/** Reads the object path of each public export, keyed by its PublicExportHash. */
	void ReadPublicExportPaths(TMap<uint64, FSoftObjectPath>& OutPathsByPublicExportHash);

	/**
	 * Constructs a Map from ObjectPath -> ObjectData for each export. ObjectData.ClassPath is null for exports whose
	 * class can not be resolved. ObjectPaths are as in GetExportPaths. Classes imported from other packages are
	 * resolved by reading those packages from the IoDispatcher.
	 * @param OutExports[SoftObjectPath].Value == FObjectData
	 */
	bool ReadLinkerObjects(TMap<FSoftObjectPath, FPackageReader::FObjectData>& OutExports);

private:
	/** Parses Header from Data and Size. */
	bool ReadHeader(FString* OutErrorMessage);
	void Reset();

	/** GetExportPath helper. Recursively constructs ExportPaths[OuterIndex] and then ExportPaths[ExportIndex]. */
	void ConstructExportPath(int32 ExportIndex, FName PackageName, TBitArray<>& Visited);

	/** Synchronously reads the given byte range of an IoDispatcher chunk. */
	static bool TryReadIoChunkRange(const FIoChunkId& ChunkId, uint64 Offset, uint64 Size, FIoBuffer& OutBuffer);

	FString LongPackageName;
	/** Owns the memory of Data when the header was read from the IoDispatcher. */
	FIoBuffer HeaderBuffer;
	const uint8* Data = nullptr;
	int64 Size = 0;
	FZenPackageHeader Header;
	TOptional<TArray<FSoftObjectPath>> ExportPaths;
};

} // namespace UE::Cook
