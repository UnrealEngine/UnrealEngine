// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	EditorShaderCodeArchive.h: Declaration of FEditorShaderCodeArchive
=============================================================================*/

#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/HashTable.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "Memory/SharedBuffer.h"
#include "Misc/SecureHash.h"
#include "Serialization/Archive.h"
#include "ShaderCodeArchive.h"
#include "ShaderLibrary/ShaderCodeLibraryUtilities.h" // ESaveToDiskTarget. Maybe put it in a separate header to avoid the need to include ShaderCodeLibraryUtilities.h?
#include "Templates/Function.h"
#include "UObject/NameTypes.h"


class IShaderFormat;
namespace UE::Cook::Artifact { struct FUpdateOplogPackagesContext; }

/**
 * Shader code statistics structure used by FEditorShaderCodeArchive.
 */
struct FShaderCodeStats
{
	struct FPerTypeStats
	{
		int64 ShadersSize = 0;
		int32 NumShaders = 0;
	};

	int32 NumShaderMaps = 0;
	/** Maps from a shader type hash (see FShaderMapResourceCode::FShaderEditorOnlyDataEntry::ShaderTypeHashes) to its statistics. */
	TMap<uint64, FPerTypeStats> ShaderTypeStats;
};

/**
 * Wrapper class to create chunks of serialized shaders and write them to a *.ushaderbytecode output file during cooking.
 * See also FEditorShaderStableInfo.
 */
class FEditorShaderCodeArchive
{
	using ECookShaderLibrarySource = ShaderCodeArchive::ECookShaderLibrarySource;
	using ESaveToDiskTarget = UE::ShaderLibrary::Private::ESaveToDiskTarget;

	const FName FormatName;
	FString LibraryName;
	FSerializedShaderArchive SerializedShaders;

	/**
	 * The element at index N holds the ShaderCode for the element of SerializedShaders.ShaderEntries at index N.
	 * In MultiprocessCooking elements can be empty if they have been transferred to the Director (bHasCopiedAndCleared will be true in this case).
	 */
	TArray<FSharedBuffer> ShaderCode;

	/** A list of ShaderMaps that have not yet been copied to the CookDirector. Used only by MultiprocessCookWorkers. */
	TSet<int32> ShaderMapsToCopy;

	/** True if CopyToArchiveAndClear has been called, otherwise false. If false we avoid doing some tracking since it might never be used. */
	bool bHasCopiedAndCleared = false;

	const IShaderFormat* const Format = nullptr;
	const bool bNeedsDeterministicOrder = false;

public:
	FEditorShaderCodeArchive(FName InFormat, bool bInNeedsDeterministicOrder);
	~FEditorShaderCodeArchive();

	/** Returns the IShaderFormat interface this code archive was created with. */
	FORCEINLINE const IShaderFormat* GetFormat() const
	{
		return Format;
	}

	/** Resets the library name and flushes all serialized shaders and their shader code. */
	void OpenLibrary(FString const& Name);

	/** Clears the library name and validates the specified library name was opened previously. */
	void CloseLibrary(FString const& Name);

	/** Returns true if the serialized shaders contain the specified shader map hash. */
	FORCEINLINE bool HasShaderMap(const FSHAHash& Hash) const
	{
		return SerializedShaders.FindShaderMap(Hash) != INDEX_NONE;
	}

	/** Returns true if this archive has no serialized shaders. */
	FORCEINLINE bool IsEmpty() const
	{
		return SerializedShaders.GetNumShaders() == 0;
	}

	/** Adds and deduplicates shader code from the specified shader map resoure to the list of serialized shaders. */
	int32 AddShaderCode(FShaderCodeStats& CodeStats, const FShaderMapResourceCode* Code,
		const FShaderMapAssetPaths& AssociatedAssets, ECookShaderLibrarySource CookSource);

	/** Returns true if this archive has any data that can be copied in CopyToArchiveAndClear(). */
	bool HasDataToCopy() const;

	/** Writes the specified transfer archive and transfer code with the compact binary writer.
	 * This is only a member function for consistency with FEditorShaderStableInfo. */
	void CopyToCompactBinary(FCbWriter& Writer, FSerializedShaderArchive& TransferArchive, TArray<uint8>& TransferCode);

	/** Loads (LoadFromCompactBinary) and appends (AppendFromArchive) all serialized shaders from the specified compact binary field to this archive. */
	bool AppendFromCompactBinary(FCbFieldView Field, FShaderCodeStats& CodeStats, ECookShaderLibrarySource CookSource);

	/** Copies all serialized shaders to the target archive and its flat shader code array.
	 * This also flushes the shared buffer of all serialized shaders in this archive to release potentially large amounts of memory.
	 * If output parameter bOutRanOutOfRoom is true after this call, additional serialized shaders should be copied into the next target archive. */
	void CopyToArchiveAndClear(FSerializedShaderArchive& TargetArchive, TArray<uint8>& TargetFlatShaderCode,
		bool& bOutRanOutOfRoom, int64 MaxShaderSize, int64 MaxShaderCount, ECookShaderLibrarySource CookSource);

	/** Appends all entries of the source archive to the list of serialized shaders in this archive, including copies of the shader code. */
	bool AppendFromArchive(const FSerializedShaderArchive& SourceArchive, TConstArrayView64<uint8> SourceFlatShaderCode,
		FShaderCodeStats& CodeStats, ECookShaderLibrarySource CookSource);

	/** Produces another archive that contains the code only for these assets */
	TUniquePtr<FEditorShaderCodeArchive> CreateChunk(int ChunkId, const TSet<FName>& PackagesInChunk);

	/** Adds entries for the specified shader map from another archive with all its individual shaders and their code to this archive. */
	int32 AddShaderCode(int32 OtherShaderMapIndex, const FEditorShaderCodeArchive& OtherArchive,
		ECookShaderLibrarySource CookSource);

	/** Shortcut to add shader code library from directory . */
	FORCEINLINE void AddShaderCodeLibraryFromDirectory(const FString& BaseDir, FShaderCodeStats& CodeStats,
		ECookShaderLibrarySource CookSource)
	{
		AddShaderCodeLibraryByName(BaseDir, LibraryName, CodeStats, CookSource);
	}

	/** Reads all existing shader code entries from file and adds them to this library. This marks the end of populating this archive. */
	FORCEINLINE void FinishPopulate(const FString& OutputDir, FShaderCodeStats& CodeStats,
		ECookShaderLibrarySource CookSource)
	{
		AddExistingShaderCodeLibrary(OutputDir, CodeStats, CookSource);
	}

	/** Resets bReferencedByOplog and bReferencedByStaging to false for all shadermap-asset associations. */
	void InitializeReferenceTracking();

	/** Called by the cooker to report which assets are referenced in the current cook or in incrementalcook oplog. */
	void UpdateOplogPackages(UE::Cook::Artifact::FUpdateOplogPackagesContext& Context);

	/** Called by the cooker to ask the archive to prune no-longer referenced shaders. */
	void Prune();

	/** Saves this shader archive to disk:
	 * Shader entries and all their code to *.ushaderbytecode file,
	 * Asset-shader associations to *.assetinfo.json file,
	 * and shader type information to *.stinfo file. */
	bool SaveToDisk(const FString& OutputDir, const FString& MetaOutputDir,
		ESaveToDiskTarget Target = ESaveToDiskTarget::Staging, TArray<FString>* OutputFilenames = nullptr);

	/** Creates a native shader library for this archive, returns the output filenames,
	 * and deletes the shader code and pipeline files as they are no longer needed. */
	bool PackageNativeShaderLibrary(const FString& ShaderCodeDir, TArray<FString>* OutputFilenames = nullptr);

	/** Prints the shader library statistics to the log. */
	void DumpStatsAndDebugInfo();

	/** Invokes the specified callback for each asset that references the specified shader type hash.
	 * This can be slow and should only be used for debugging code or fallback conditions for assertions.
	 * The callback must return true to continue iterating. */
	void ForEachAssetReferencingShaderType(uint64 InShaderTypeHash, FSerializedShaderArchive::FAssetFilterFunctionRef AssetReferenceCallback) const;

public:
	/** Loads all existing shader code libraries from the new meta data directory and patches their entries into this archive. */
	static bool CreatePatchLibrary(FName FormatName, FString const& LibraryName, TArray<FString> const& OldMetaDataDirs, FString const& NewMetaDataDir, FString const& OutDir, bool bNativeFormat, bool bNeedsDeterministicOrder);

	TUniquePtr<FEditorShaderCodeArchive> CreateArchiveFromAssetsReferencedByStaging();
	TUniquePtr<FEditorShaderCodeArchive> CreateArchiveFromAssetsReferencedByOplog();
	TUniquePtr<FEditorShaderCodeArchive> CreateArchiveFromAssetsOnlyReferencedByOplog();

private:
	TUniquePtr<FEditorShaderCodeArchive> CreateArchiveFromFilteredAssets(const FString& NewLibraryName, FSerializedShaderArchive::FAssetFilterFunctionRef ShouldKeepAsset);

	// Calls AddShaderCode() for all shader maps from the new library unless they were already added in one of the old libraries.
	void MakePatchLibrary(TArray<FEditorShaderCodeArchive*> const& OldLibraries, FEditorShaderCodeArchive const& NewLibrary);

	struct FShaderCodeReadInfo
	{
		int64 ShaderCodeIndex;
		int64 Offset;
		int32 Size;
	};

	void AddExistingShaderCodeLibrary(FString const& OutputDir, FShaderCodeStats& CodeStats,
		ECookShaderLibrarySource CookSource);
	bool LoadExistingShaderCodeLibrary(FString const& MetaDataDir, ECookShaderLibrarySource CookSource);
	int32 PrepareAddShaderCode(FShaderCodeStats& CodeStats, int32 OtherShaderMapIndex,
		const FSerializedShaderArchive& OtherShaders, TArray<FShaderCodeReadInfo>& ReadInfo,
		ECookShaderLibrarySource CookSource);

	enum class EShaderCodeReadStatus : uint8
	{
		OK,
		FileNotFound,
		MalformedArchive,
		VersionMismatch,
	};

	EShaderCodeReadStatus AddShaderCodeLibraryByName(const FString& BaseDir, const FString& InLibraryName,
		FShaderCodeStats& CodeStats, ECookShaderLibrarySource CookSource);
	EShaderCodeReadStatus ReadShaderCode(FArchive& Ar, TArray<FShaderCodeReadInfo>& ReadInfo);
	EShaderCodeReadStatus ReadShaderCodeBlock(FArchive& Ar, int64 StartOffset, const TArrayView<FShaderCodeReadInfo>& BlockReadInfo);

	void MarkShaderMapDirty(int32 ShaderMapIndex);
	void MarkAllShaderMapsDirty();

	// Wrapper to move all data from InArchive into this archive.
	// Constant members such as Format and such must be equal since they must never change.
	void AssignFrom(FEditorShaderCodeArchive& InArchive);

};

#endif // WITH_EDITOR
