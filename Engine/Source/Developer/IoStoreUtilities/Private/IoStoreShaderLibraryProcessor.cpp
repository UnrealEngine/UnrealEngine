// Copyright Epic Games, Inc. All Rights Reserved.

#include "IoStoreShaderLibraryProcessor.h"

#include "Async/ParallelFor.h"
#include "IO/IoStore.h"
#include "IoStoreUtilitiesCore.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/LargeMemoryReader.h"
#include "Serialization/LargeMemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "ShaderCodeArchive.h"


#define IOSTORE_CPU_SCOPE(NAME) TRACE_CPUPROFILER_EVENT_SCOPE(IoStore##NAME);
#define IOSTORE_CPU_SCOPE_DATA(NAME, DATA) TRACE_CPUPROFILER_EVENT_SCOPE(IoStore##NAME);

namespace UE::IoStore::Private
{

static bool LoadShaderAssetInfo(const FString& Filename, FCookedPackageStore* PackageStore, TMap<FSHAHash, TSet<FName>>& OutShaderCodeToAssets)
{
	FString JsonText;
	if (PackageStore && PackageStore->HasZenStoreClient())
	{
		FIoChunkId ChunkId = PackageStore->GetChunkIdFromFileName(Filename);
		if (!ChunkId.IsValid())
		{
			return false;
		}
		TIoStatusOr<FIoBuffer> Buffer = PackageStore->ReadChunk(ChunkId);
		if (!Buffer.IsOk())
		{
			return false;
		}
		FFileHelper::BufferToString(JsonText, Buffer.ValueOrDie().GetData(), (int32)Buffer.ValueOrDie().GetSize());
	}
	else
	{
		if (!FFileHelper::LoadFileToString(JsonText, *Filename))
		{
			return false;
		}
	}

	TSharedPtr<FJsonObject> JsonObject;
	TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(JsonText);

	if (!FJsonSerializer::Deserialize(Reader, JsonObject) || !JsonObject.IsValid())
	{
		return false;
	}

	TSharedPtr<FJsonValue> AssetInfoArrayValue = JsonObject->Values.FindRef(TEXT("ShaderCodeToAssets"));
	if (!AssetInfoArrayValue.IsValid())
	{
		return false;
	}

	TArray<TSharedPtr<FJsonValue>> AssetInfoArray = AssetInfoArrayValue->AsArray();
	for (int32 IdxPair = 0, NumPairs = AssetInfoArray.Num(); IdxPair < NumPairs; ++IdxPair)
	{
		TSharedPtr<FJsonObject> Pair = AssetInfoArray[IdxPair]->AsObject();
		if (Pair.IsValid())
		{
			TSharedPtr<FJsonValue> ShaderMapHashJson = Pair->Values.FindRef(TEXT("ShaderMapHash"));
			if (!ShaderMapHashJson.IsValid())
			{
				continue;
			}
			FSHAHash ShaderMapHash;
			ShaderMapHash.FromString(ShaderMapHashJson->AsString());

			TSharedPtr<FJsonValue> AssetPathsArrayValue = Pair->Values.FindRef(TEXT("Assets"));
			if (!AssetPathsArrayValue.IsValid())
			{
				continue;
			}

			TSet<FName>& Assets = OutShaderCodeToAssets.Add(ShaderMapHash);
			TArray<TSharedPtr<FJsonValue>> AssetPathsArray = AssetPathsArrayValue->AsArray();
			for (int32 IdxAsset = 0, NumAssets = AssetPathsArray.Num(); IdxAsset < NumAssets; ++IdxAsset)
			{
				Assets.Add(FName(*AssetPathsArray[IdxAsset]->AsString()));
			}
		}
	}
	return true;
}

struct FShaderLibraryFileInfo
{
	FString LibraryName;
	FName FormatName;

	// Initializes library and format name from the specified *.ushaderbytecode file.
	bool ParseFromFilename(const TCHAR* Filename)
	{
		// ShaderArchive-<MyProject>_Chunk<N>-<ShaderFormat>-<ShaderPlatform>.ushaderbytecode
		// E.g. "ShaderArchive-Lyra_Chunk0-PCD3D_SM6-PCD3D_SM6.ushaderbytecode
		FStringView BaseFilenameView = FPathViews::GetBaseFilename(Filename);
		int32 FormatStartIndex = -1;
		if (!BaseFilenameView.FindLastChar('-', FormatStartIndex))
		{
			UE_LOG(LogIoStore, Error, TEXT("Invalid shader code library filename '%s'."), Filename);
			return false;
		}
		int32 LibraryNameStartIndex = -1;
		if (!BaseFilenameView.FindChar('-', LibraryNameStartIndex) || FormatStartIndex - LibraryNameStartIndex <= 1)
		{
			UE_LOG(LogIoStore, Error, TEXT("Invalid shader code library filename '%s'."), Filename);
			return false;
		}
		this->LibraryName = FString(BaseFilenameView.Mid(LibraryNameStartIndex + 1, FormatStartIndex - LibraryNameStartIndex - 1));
		this->FormatName = FName(BaseFilenameView.RightChop(FormatStartIndex + 1));
		return true;
	}

	// Returns the ShaderAssetInfo JSON filename that belongs to the respective *.ushaderbytecode file.
	FString GetAssetInfoFilename() const
	{
		//@todo-lh - Should be merged with GetShaderAssetInfoFilename() in ShaderCodeLibrary.cpp
		return FString::Printf(TEXT("ShaderAssetInfo-%s-%s.assetinfo.json"), *LibraryName, *FormatName.ToString());
	}
};

class FSerializedShaderArchiveContainer : public FSerializedShaderArchive
{
	FIoBuffer LibraryBuffer;
	int64 OffsetToShaderCode;

public:
	// Loads the shader library buffer either from package store or from local file.
	bool Load(const TCHAR* InFilename, FIoChunkId InChunkId, FCookedPackageStore* PackageStore)
	{
		if (PackageStore && PackageStore->HasZenStoreClient() && InChunkId.IsValid())
		{
			TIoStatusOr<FIoBuffer> ReadChunkResult = PackageStore->ReadChunk(InChunkId);
			if (!ReadChunkResult.IsOk())
			{
				UE_LOG(LogIoStore, Error,
					TEXT("Missing shader code libary ChunkId. ChunkId = '%s'. InFilename = '%s'. IOStatus = '%s'."),
					*LexToString(InChunkId), InFilename ? InFilename : TEXT("<nullptr>"),
					*ReadChunkResult.Status().ToString());
				return false;
			}
			LibraryBuffer = ReadChunkResult.ConsumeValueOrDie();
		}
		else
		{
			TUniquePtr<FArchive> LibraryAr(IFileManager::Get().CreateFileReader(InFilename));
			if (!LibraryAr)
			{
				UE_LOG(LogIoStore, Error, TEXT("Missing shader code library file '%s'."), InFilename);
				return false;
			}

			LibraryBuffer = FIoBuffer(LibraryAr->TotalSize());
			LibraryAr->Serialize(LibraryBuffer.GetData(), LibraryBuffer.GetSize());
		}

		// Serialize shader archive header and store offset to start of shader code payload
		FLargeMemoryReader LibraryAr(LibraryBuffer.GetData(), LibraryBuffer.GetSize());
		uint32 Version;
		LibraryAr << Version;

		LibraryAr << *this;
		OffsetToShaderCode = LibraryAr.Tell();

		return true;
	}

	// Loads and decompresses the specified shader into the destination buffer and returns the advanced pointer of the destination after the new copy.
	uint8* LoadAndDecompressShader(uint8* Destination, int32 ShaderIndex) const
	{
		const FShaderCodeEntry& IndividuallyCompressedShader = ShaderEntries[ShaderIndex];
		{
			// small shaders might be stored without compression, handle them here
			if (IndividuallyCompressedShader.Size == IndividuallyCompressedShader.UncompressedSize)
			{
				FMemory::Memcpy(Destination, GetShaderCodeDataStart() + IndividuallyCompressedShader.Offset, IndividuallyCompressedShader.Size);
			}
			else
			{
				// This function will crash if decompression fails.
				ShaderCodeArchive::DecompressShaderWithOodle(Destination, IndividuallyCompressedShader.UncompressedSize, GetShaderCodeDataStart() + IndividuallyCompressedShader.Offset, IndividuallyCompressedShader.Size);
			}
		}
		return Destination + IndividuallyCompressedShader.UncompressedSize;
	}

	// Returns a pointer to the start of shader code payload to read from.
	const uint8* GetShaderCodeDataStart() const
	{
		return LibraryBuffer.GetData() + OffsetToShaderCode;
	}
};

// Shader map hash with its IoChunk Ids of all its shader groups
struct FShaderGroupIoChunkMap
{
	FSHAHash ShaderMapHash;
	TArray<FIoChunkId> ShaderGroupChunkIds;
};

static bool ConvertToIoStoreShaderLibrary(
	const TCHAR* InFilename,
	FIoChunkId InChunkId,
	FCookedPackageStore* PackageStore,
	FOodleDataCompression::ECompressor InShaderOodleCompressor,
	FOodleDataCompression::ECompressionLevel InShaderOodleLevel,
	TTuple<FIoChunkId, FIoBuffer>& OutLibraryIoChunk,
	TArray<FShaderGroupIoChunk>& OutCodeIoChunks,
	TArray<FShaderGroupIoChunkMap>& OutShaderMaps,
	TArray<TTuple<FSHAHash, FShaderMapAssetPaths>>& OutShaderMapAssetAssociations)
{
	IOSTORE_CPU_SCOPE(ConvertShaderLibrary);

	FShaderLibraryFileInfo LibraryFileInfo;
	if (!LibraryFileInfo.ParseFromFilename(InFilename))
	{
		return false;
	}

	FSerializedShaderArchiveContainer SerializedShaders;
	if (!SerializedShaders.Load(InFilename, InChunkId, PackageStore))
	{
		return false;
	}

	const FString AssetInfoFilename = FPaths::GetPath(InFilename) / LibraryFileInfo.GetAssetInfoFilename();
	TMap<FSHAHash, FShaderMapAssetPaths> ShaderCodeToAssets;
	if (!LoadShaderAssetInfo(AssetInfoFilename, PackageStore && InChunkId.IsValid() ? PackageStore : nullptr, ShaderCodeToAssets))
	{
		UE_LOG(LogIoStore, Error, TEXT("Failed loading asset asset info file '%s'"), *AssetInfoFilename);
		return false;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*LibraryFileInfo.LibraryName);

	// Create IoStore code archived for all serialized shaders. This will organize the shaders into groups.
	FIoStoreShaderCodeArchiveHeader IoStoreLibraryHeader;
	FIoStoreShaderCodeArchive::CreateIoStoreShaderCodeArchiveHeader(LibraryFileInfo.FormatName, SerializedShaders, IoStoreLibraryHeader);
	checkf(SerializedShaders.ShaderEntries.Num() == IoStoreLibraryHeader.ShaderEntries.Num(), TEXT("IoStore header has different number of shaders (%d) than the original library (%d)"),
		IoStoreLibraryHeader.ShaderEntries.Num(), SerializedShaders.ShaderEntries.Num());
	checkf(SerializedShaders.ShaderMapEntries.Num() == IoStoreLibraryHeader.ShaderMapEntries.Num(), TEXT("IoStore header has different number of shadermaps (%d) than the original library (%d)"),
		IoStoreLibraryHeader.ShaderMapEntries.Num(), SerializedShaders.ShaderMapEntries.Num());

	// Load all the shaders, decompress them and recompress into groups. Each code chunk is shader group chunk now.
	// This also updates group's compressed size, the only value left to calculate.
	int32 GroupCount = IoStoreLibraryHeader.ShaderGroupEntries.Num();
	OutCodeIoChunks.SetNum(GroupCount);
	FCriticalSection DiskArchiveAccess;
	ParallelFor(OutCodeIoChunks.Num(),
		[&OutCodeIoChunks, &IoStoreLibraryHeader, &DiskArchiveAccess, &SerializedShaders, InShaderOodleCompressor, InShaderOodleLevel](int32 GroupIndex)
		{
			FIoStoreShaderGroupEntry& Group = IoStoreLibraryHeader.ShaderGroupEntries[GroupIndex];
			uint8* UncompressedGroupMemory = reinterpret_cast<uint8*>(FMemory::Malloc(Group.UncompressedSize));
			check(UncompressedGroupMemory);

			int32 SmallestShaderInGroupByOrdinal = MAX_int32;
			uint8* ShaderStart = UncompressedGroupMemory;
			// Not worth to special-case for group size of 1 (by converting to copy) - such groups are very fast to decompress and recompress.
			for (uint32 IdxShaderInGroup = 0; IdxShaderInGroup < Group.NumShaders; ++IdxShaderInGroup)
			{
				const int32 ShaderIndex = IoStoreLibraryHeader.ShaderIndices[Group.ShaderIndicesOffset + IdxShaderInGroup];
				SmallestShaderInGroupByOrdinal = FMath::Min(SmallestShaderInGroupByOrdinal, ShaderIndex);
				const FIoStoreShaderCodeEntry& Shader = IoStoreLibraryHeader.ShaderEntries[ShaderIndex];

				checkf((reinterpret_cast<uint64>(ShaderStart) - reinterpret_cast<uint64>(UncompressedGroupMemory)) == Shader.UncompressedOffsetInGroup,
					TEXT("Shader uncompressed offset in group does not agree with its actual placement: Shader.UncompressedOffsetInGroup=%llu, actual=%llu"),
					Shader.UncompressedOffsetInGroup, (reinterpret_cast<uint64>(ShaderStart) - reinterpret_cast<uint64>(UncompressedGroupMemory))
				);

				// load and decompress the shader at the desired offset
				ShaderStart = SerializedShaders.LoadAndDecompressShader(ShaderStart, ShaderIndex);
			}

			checkf((reinterpret_cast<uint64>(ShaderStart) - reinterpret_cast<uint64>(UncompressedGroupMemory)) == Group.UncompressedSize,
				TEXT("Uncompressed shader group size does not agree with the actual results (Group.UncompressedSize=%llu, actual=%llu)"),
				Group.UncompressedSize, (reinterpret_cast<uint64>(ShaderStart) - reinterpret_cast<uint64>(UncompressedGroupMemory)));

			// now compress the whole group
			int64 CompressedGroupSize = 0;
			uint8* CompressedShaderGroupMemory = nullptr;
			ShaderCodeArchive::CompressShaderWithOodle(nullptr, CompressedGroupSize, UncompressedGroupMemory, Group.UncompressedSize, InShaderOodleCompressor, InShaderOodleLevel);
			checkf(CompressedGroupSize > 0, TEXT("CompressedGroupSize estimate seems wrong (%lld)"), CompressedGroupSize);

			CompressedShaderGroupMemory = reinterpret_cast<uint8*>(FMemory::Malloc(CompressedGroupSize));
			bool bCompressed = ShaderCodeArchive::CompressShaderWithOodle(CompressedShaderGroupMemory, CompressedGroupSize, UncompressedGroupMemory, Group.UncompressedSize, InShaderOodleCompressor, InShaderOodleLevel);
			checkf(bCompressed, TEXT("We could not compress the shader group after providing an estimated memory."));

			// Write out IoChunk for current shader group
			{
				FShaderGroupIoChunk& OutCodeIoChunk = OutCodeIoChunks[GroupIndex];
				OutCodeIoChunk.ChunkId = IoStoreLibraryHeader.ShaderGroupIoHashes[GroupIndex];
				// This value is the load order factor for the group (the smaller, the more likely), that IoStore will use to sort the chunks.
				// We calculate it as the smallest shader index in the group, which shouldn't be bad. Arguably a better way would be to get the lowest-numbered shadermap that references _any_ shader in the group, 
				// but it's much, much slower to calculate and the resulting order would be likely the same/similar most of the time
				checkf(SmallestShaderInGroupByOrdinal >= 0 && SmallestShaderInGroupByOrdinal < IoStoreLibraryHeader.ShaderEntries.Num(), TEXT("SmallestShaderInGroupByOrdinal has an invalid value of %d (not within [0, %d) range as expected)"),
					SmallestShaderInGroupByOrdinal, IoStoreLibraryHeader.ShaderEntries.Num());
				OutCodeIoChunk.LoadOrderFactor = static_cast<uint32>(SmallestShaderInGroupByOrdinal);

				// Copy shader group payload into IoBuffer
				if (CompressedGroupSize < Group.UncompressedSize)
				{
					OutCodeIoChunk.CodeIoBuffer = FIoBuffer(CompressedGroupSize);
					FMemory::Memcpy(OutCodeIoChunk.CodeIoBuffer.GetData(), CompressedShaderGroupMemory, CompressedGroupSize);
					Group.CompressedSize = CompressedGroupSize;
				}
				else
				{
					// store uncompressed (unlikely, but happens for a 200-byte sized shader that happens to get its own group)
					OutCodeIoChunk.CodeIoBuffer = FIoBuffer(Group.UncompressedSize);
					FMemory::Memcpy(OutCodeIoChunk.CodeIoBuffer.GetData(), UncompressedGroupMemory, Group.UncompressedSize);
					Group.CompressedSize = Group.UncompressedSize;
				}
			}

			FMemory::Free(UncompressedGroupMemory);
			FMemory::Free(CompressedShaderGroupMemory);
		},
		EParallelForFlags::Unbalanced
	);

	// Calculate and log stats
	int64 TotalUncompressedSizeViaGroups = 0;	// calculate total uncompressed size twice for a sanity check
	int64 TotalUncompressedSizeViaShaders = 0;
	int64 TotalIndividuallyCompressedSize = 0;
	int64 TotalGroupCompressedSize = 0;
	for (int32 IdxGroup = 0, NumGroups = IoStoreLibraryHeader.ShaderGroupEntries.Num(); IdxGroup < NumGroups; ++IdxGroup)
	{
		FIoStoreShaderGroupEntry& Group = IoStoreLibraryHeader.ShaderGroupEntries[IdxGroup];
		TotalGroupCompressedSize += Group.CompressedSize;
		TotalUncompressedSizeViaGroups += Group.UncompressedSize;

		// now go via shaders
		for (uint32 IdxShaderInGroup = 0; IdxShaderInGroup < Group.NumShaders; ++IdxShaderInGroup)
		{
			int32 ShaderIndex = IoStoreLibraryHeader.ShaderIndices[Group.ShaderIndicesOffset + IdxShaderInGroup];
			const FShaderCodeEntry& IndividuallyCompressedShader = SerializedShaders.ShaderEntries[ShaderIndex];

			TotalIndividuallyCompressedSize += IndividuallyCompressedShader.Size;
			TotalUncompressedSizeViaShaders += IndividuallyCompressedShader.UncompressedSize;
		}
	}

	checkf(TotalUncompressedSizeViaGroups == TotalUncompressedSizeViaShaders,
		TEXT("Sanity check failure: total uncompressed shader size differs if calculated via shader groups (%lld) or individual shaders (%lld)"),
		TotalUncompressedSizeViaGroups, TotalUncompressedSizeViaShaders
	);

	UE_LOG(LogIoStore, Display,
		TEXT("%s(%s): Recompressed %d shaders as %d groups. Library size changed from %lld KB (%.2f : 1 ratio) to %lld KB (%.2f : 1 ratio), %.2f%% of previous."),
		*LibraryFileInfo.LibraryName,
		*LibraryFileInfo.FormatName.ToString(),
		SerializedShaders.ShaderEntries.Num(),
		IoStoreLibraryHeader.ShaderGroupEntries.Num(),
		TotalIndividuallyCompressedSize / 1024,
		static_cast<double>(TotalUncompressedSizeViaShaders) / static_cast<double>(TotalIndividuallyCompressedSize),
		TotalGroupCompressedSize / 1024,
		static_cast<double>(TotalUncompressedSizeViaShaders) / static_cast<double>(TotalGroupCompressedSize),
		100.0 * static_cast<double>(TotalGroupCompressedSize) / static_cast<double>(TotalIndividuallyCompressedSize)
	);

	FLargeMemoryWriter IoStoreLibraryAr(0, true);
	FIoStoreShaderCodeArchive::SaveIoStoreShaderCodeArchive(IoStoreLibraryHeader, IoStoreLibraryAr);
	OutLibraryIoChunk.Key = FIoStoreShaderCodeArchive::GetShaderCodeArchiveChunkId(LibraryFileInfo.LibraryName, LibraryFileInfo.FormatName);
	int64 TotalSize = IoStoreLibraryAr.TotalSize();
	OutLibraryIoChunk.Value = FIoBuffer(FIoBuffer::AssumeOwnership, IoStoreLibraryAr.ReleaseOwnership(), TotalSize);

	// Return shadermaps: own hash and array of shader group IoChunk Ids
	{
		int32 ShaderMapCount = IoStoreLibraryHeader.ShaderMapHashes.Num();
		OutShaderMaps.SetNum(ShaderMapCount);
		ParallelFor(OutShaderMaps.Num(),
			[&OutShaderMaps, &IoStoreLibraryHeader](int32 ShaderMapIndex)
			{
				FShaderGroupIoChunkMap& OutShaderMap = OutShaderMaps[ShaderMapIndex];
				OutShaderMap.ShaderMapHash = IoStoreLibraryHeader.ShaderMapHashes[ShaderMapIndex];
				const FIoStoreShaderMapEntry& ShaderMapEntry = IoStoreLibraryHeader.ShaderMapEntries[ShaderMapIndex];
				int32 LookupIndexEnd = ShaderMapEntry.ShaderIndicesOffset + ShaderMapEntry.NumShaders;
				OutShaderMap.ShaderGroupChunkIds.Reserve(ShaderMapEntry.NumShaders);	// worst-case, 1 group == 1 shader
				for (int32 ShaderLookupIndex = ShaderMapEntry.ShaderIndicesOffset; ShaderLookupIndex < LookupIndexEnd; ++ShaderLookupIndex)
				{
					int32 ShaderIndex = IoStoreLibraryHeader.ShaderIndices[ShaderLookupIndex];
					int32 GroupIndex = IoStoreLibraryHeader.ShaderEntries[ShaderIndex].ShaderGroupIndex;
					OutShaderMap.ShaderGroupChunkIds.AddUnique(IoStoreLibraryHeader.ShaderGroupIoHashes[GroupIndex]);
				}
			},
			EParallelForFlags::Unbalanced
		);
	}

	// Return associations between shader maps and all their asset paths
	OutShaderMapAssetAssociations.Reserve(ShaderCodeToAssets.Num());
	for (auto& KV : ShaderCodeToAssets)
	{
		OutShaderMapAssetAssociations.Emplace(KV.Key, MoveTemp(KV.Value));
	}

	return true;
}

void FIoStoreShaderLibraryProcessor::ProcessShaderLibraries(const FIoStoreArguments& Arguments, TArray<FContainerTargetSpec*>& ContainerTargets, FIoStoreShaderLibraryOutput& Output)
{
	IOSTORE_CPU_SCOPE(ProcessShaderLibraries);

	const double LibraryStart = FPlatformTime::Seconds();

	{
		IOSTORE_CPU_SCOPE(ConvertShaderLibraries);
		for (FContainerTargetSpec* ContainerTarget : ContainerTargets)
		{
			for (FContainerTargetFile& TargetFile : ContainerTarget->TargetFiles)
			{
				if (TargetFile.ChunkType == EContainerChunkType::ShaderCodeLibrary)
				{
					if (!ProcessShaderLibraryFromTargetFile(Arguments, TargetFile, Output))
					{
						UE_LOG(LogIoStore, Warning, TEXT("Failed converting shader library '%s'"), *TargetFile.NormalizedSourcePath);
					}
				}
			}
		}
	}

	{
		IOSTORE_CPU_SCOPE(UpdatePackageStoreShaders);
		for (FContainerTargetSpec* ContainerTarget : ContainerTargets)
		{
			for (FCookedPackage* Package : ContainerTarget->Packages)
			{
				UpdatePackageStoreShaders(Package, ContainerTarget->Name);
			}
		}
	}

	{
		IOSTORE_CPU_SCOPE(AddShaderCodeToContainer);
		for (FContainerTargetSpec* ContainerTarget : ContainerTargets)
		{
			AddAllReferencedShadersToContainerTarget(ContainerTarget, Output);
		}
	}

	const double LibraryEnd = FPlatformTime::Seconds();
	UE_LOG(LogIoStore, Display, TEXT("Shaders processed in %.2f seconds"), LibraryEnd - LibraryStart);
}

bool FIoStoreShaderLibraryProcessor::ProcessShaderLibraryFromTargetFile(const FIoStoreArguments& Arguments, FContainerTargetFile& TargetFile, FIoStoreShaderLibraryOutput& Output)
{
	FContainerTargetSpec* ContainerTarget = TargetFile.ContainerTarget;
	checkf(ContainerTarget, TEXT("Target file for shader library '%s' is missing its parent node (ContainerTarget is null)"), *TargetFile.NormalizedSourcePath);

	TSet<FShaderInfo*>& ContainerShaderLibraryShaders = ContainerTargetToShaderLibrary.FindOrAdd(ContainerTarget);

	TArray<FShaderGroupIoChunkMap> ShaderMaps;
	TTuple<FIoChunkId, FIoBuffer> LibraryChunk;
	TArray<FShaderGroupIoChunk> CodeChunks;
	TArray<TTuple<FSHAHash, FShaderMapAssetPaths>> ShaderMapAssetAssociations;
	if (!ConvertToIoStoreShaderLibrary(*TargetFile.NormalizedSourcePath, TargetFile.ChunkId, Arguments.PackageStore.Get(), Arguments.ShaderOodleCompressor, Arguments.ShaderOodleLevel, LibraryChunk, CodeChunks, ShaderMaps, ShaderMapAssetAssociations))
	{
		return false;
	}
	TargetFile.ChunkId = LibraryChunk.Key;
	TargetFile.SourceBuffer.Emplace(LibraryChunk.Value);
	TargetFile.SourceSize = LibraryChunk.Value.GetSize();

	const bool bIsGlobalShaderLibrary = FPaths::GetCleanFilename(TargetFile.NormalizedSourcePath).StartsWith(TEXT("ShaderArchive-Global-"));
	const FShaderInfo::EShaderType ShaderType = bIsGlobalShaderLibrary ? FShaderInfo::Global : FShaderInfo::Normal;
	for (const FShaderGroupIoChunk& CodeChunk : CodeChunks)
	{
		const FIoChunkId& ShaderChunkId = CodeChunk.ChunkId;
		FShaderInfo* ShaderInfo = ChunkIdToShaderInfoMap.FindRef(ShaderChunkId);
		if (!ShaderInfo)
		{
			ShaderInfo = new FShaderInfo();
			ShaderInfo->ShaderGroupChunk = CodeChunk;
			Output.ShaderInfos.Add(ShaderInfo);
			ChunkIdToShaderInfoMap.Add(ShaderChunkId, ShaderInfo);
		}
		else
		{
			// first, make sure that the code is exactly the same
			if (ShaderInfo->ShaderGroupChunk.CodeIoBuffer != CodeChunk.CodeIoBuffer)
			{
				UE_LOG(LogIoStore, Error, TEXT("Collision of two shader code chunks, same Id (%s), different code. Packaged game will likely crash, not being able to decompress the shaders."), *LexToString(ShaderChunkId));
			}

			// If we already exist, then we have two separate LoadOrderFactors,
			// which one we got first affects build determinism. Take the lower.
			if (ShaderInfo->ShaderGroupChunk.LoadOrderFactor > CodeChunk.LoadOrderFactor)
			{
				ShaderInfo->ShaderGroupChunk.LoadOrderFactor = CodeChunk.LoadOrderFactor;
			}
		}

		const FShaderInfo::EShaderType* CurrentShaderTypeInContainer = ShaderInfo->TypeInContainer.Find(ContainerTarget);
		if (!CurrentShaderTypeInContainer || *CurrentShaderTypeInContainer != FShaderInfo::Global)
		{
			// If a shader is both global and shared consider it to be global
			ShaderInfo->TypeInContainer.Add(ContainerTarget, ShaderType);
		}

		ContainerShaderLibraryShaders.Add(ShaderInfo);
	}

	for (const TTuple<FSHAHash, FShaderMapAssetPaths>& ShaderMapAssetAssociation : ShaderMapAssetAssociations)
	{
		for (const FName& PackageName : ShaderMapAssetAssociation.Value)
		{
			TSet<FSHAHash>& PackageShaderMaps = PackageNameToShaderMaps.FindOrAdd(PackageName);
			PackageShaderMaps.Add(ShaderMapAssetAssociation.Key);
		}
	}

	for (FShaderGroupIoChunkMap& ShaderMap : ShaderMaps)
	{
		TArray<FIoChunkId>& ShaderMapChunkIds = ShaderMapToGroupChunkIds.FindOrAdd(ShaderMap.ShaderMapHash);
		ShaderMapChunkIds.Append(MoveTemp(ShaderMap.ShaderGroupChunkIds));
	}

	return true;
}

// Adds a new entry of type EContainerChunkType::ShaderCode to the specified container target
static void AddShaderCodeToContainerTarget(FContainerTargetSpec* ContainerTarget, FShaderInfo& ShaderInfo)
{
	check(ContainerTarget);
	FContainerTargetFile& ShaderTargetFile = ContainerTarget->TargetFiles.AddDefaulted_GetRef();
	ShaderTargetFile.ContainerTarget = ContainerTarget;
	ShaderTargetFile.ChunkId = ShaderInfo.ShaderGroupChunk.ChunkId;
	ShaderTargetFile.ChunkType = EContainerChunkType::ShaderCode;
	ShaderTargetFile.bForceUncompressed = true;
	ShaderTargetFile.SourceBuffer.Emplace(ShaderInfo.ShaderGroupChunk.CodeIoBuffer);
	ShaderTargetFile.SourceSize = ShaderInfo.ShaderGroupChunk.CodeIoBuffer.DataSize();
}

void FIoStoreShaderLibraryProcessor::UpdatePackageStoreShaders(FCookedPackage* Package, const FName& ContainerTargetName)
{
	// 1. Update ShaderInfos with which packages we reference.
	// 2. Add to packages which shaders we use.
	// 3. Add to PackageStore what shaders we use.
	if (const TSet<FSHAHash>* FindShaderMapHashes = PackageNameToShaderMaps.Find(Package->PackageName))
	{
		for (const FSHAHash& ShaderMapHash : *FindShaderMapHashes)
		{
			const TArray<FIoChunkId>* FindChunkIds = ShaderMapToGroupChunkIds.Find(ShaderMapHash);
			if (!FindChunkIds)
			{
				UE_LOG(LogIoStore, Warning, TEXT("Package '%s' in '%s' referencing missing shader map '%s'"), *Package->PackageName.ToString(), *ContainerTargetName.ToString(), *ShaderMapHash.ToString());
				continue;
			}
			Package->ShaderMapHashes.Add(ShaderMapHash);

			for (const FIoChunkId& ShaderChunkId : *FindChunkIds)
			{
				FShaderInfo* ShaderInfo = ChunkIdToShaderInfoMap.FindRef(ShaderChunkId);
				if (!ShaderInfo)
				{
					UE_LOG(LogIoStore, Warning, TEXT("Package '%s' in '%s' referencing missing shader with chunk id '%s'"), *Package->PackageName.ToString(), *ContainerTargetName.ToString(), *LexToString(ShaderChunkId));
					continue;
				}

				check(ShaderInfo);
				ShaderInfo->ReferencedByPackages.Add(Package);
				Package->Shaders.AddUnique(ShaderInfo);
			}
		}
	}
	Algo::Sort(Package->ShaderMapHashes);
}

void FIoStoreShaderLibraryProcessor::AddAllReferencedShadersToContainerTarget(FContainerTargetSpec* ContainerTarget, FIoStoreShaderLibraryOutput& Output)
{
	const TSet<FShaderInfo*>* FindContainerShaderLibraryShaders = ContainerTargetToShaderLibrary.Find(ContainerTarget);
	if (!FindContainerShaderLibraryShaders)
	{
		// Early exit if package doesn't contain any shaders
		return;
	}

	for (FCookedPackage* Package : ContainerTarget->Packages)
	{
		for (FShaderInfo* ShaderInfo : Package->Shaders)
		{
			if (ShaderInfo->ReferencedByPackages.Num() == 1)
			{
				FShaderInfo::EShaderType* ShaderType = ShaderInfo->TypeInContainer.Find(ContainerTarget);
				if (ShaderType && *ShaderType != FShaderInfo::Global)
				{
					*ShaderType = FShaderInfo::Inline;
				}
			}
		}
	}

	for (FShaderInfo* ShaderInfo : *FindContainerShaderLibraryShaders)
	{
		FShaderAssociationInfo::FShaderChunkInfoKey ShaderChunkInfoKey = { ContainerTarget->Name, ShaderInfo->ShaderGroupChunk.ChunkId };
		FShaderAssociationInfo::FShaderChunkInfo& ShaderChunkInfo = Output.AssocInfo.ShaderChunkInfos.Add(ShaderChunkInfoKey);

		const FShaderInfo::EShaderType* ShaderType = ShaderInfo->TypeInContainer.Find(ContainerTarget);
		check(ShaderType);
		if (*ShaderType == FShaderInfo::Global)
		{
			ContainerTarget->GlobalShaders.Add(ShaderInfo);
			ShaderChunkInfo.Type = FShaderAssociationInfo::FShaderChunkInfo::Global;
		}
		else if (*ShaderType == FShaderInfo::Inline)
		{
			ContainerTarget->InlineShaders.Add(ShaderInfo);

			ShaderChunkInfo.Type = FShaderAssociationInfo::FShaderChunkInfo::Package;
			checkf(ShaderInfo->ReferencedByPackages.Num() == 1, TEXT("Inline shader chunks must be referenced by 1 package only, but shader chunk %s is referenced by %d"),
				*LexToString(ShaderInfo->ShaderGroupChunk.ChunkId), ShaderInfo->ReferencedByPackages.Num());

			ShaderChunkInfo.ReferencedByPackages.Add(ShaderInfo->ReferencedByPackages[FSetElementId::FromInteger(0)]->PackageName);
		}
		else if (ShaderInfo->ReferencedByPackages.Num() > 1)
		{
			ContainerTarget->SharedShaders.Add(ShaderInfo);

			ShaderChunkInfo.Type = FShaderAssociationInfo::FShaderChunkInfo::Package;

			for (const FCookedPackage* Package : ShaderInfo->ReferencedByPackages)
			{
				ShaderChunkInfo.ReferencedByPackages.Add(Package->PackageName);

				Output.AssocInfo.AddPackageShaderInfoKey(Package->PackageName, ShaderChunkInfoKey);
			}
		}
		else
		{
			//
			// Note that we can get here with shaders that get split off in to another container (e.g. sm6 shaders). 
			// Since they are in a different pakChunk they can't get inlined or shared. However, they still "belong" to
			// the referencing packages for association purposes.
			//
			if (ShaderInfo->ReferencedByPackages.Num())
			{
				ShaderChunkInfo.Type = FShaderAssociationInfo::FShaderChunkInfo::Package;

				for (FCookedPackage* Package : ShaderInfo->ReferencedByPackages)
				{
					ShaderChunkInfo.ReferencedByPackages.Add(Package->PackageName);

					Output.AssocInfo.AddPackageShaderInfoKey(Package->PackageName, ShaderChunkInfoKey);
				}
			}
			else
			{
				ShaderChunkInfo.Type = FShaderAssociationInfo::FShaderChunkInfo::Orphan;
			}

			ContainerTarget->UniqueShaders.Add(ShaderInfo);
		}
		AddShaderCodeToContainerTarget(ContainerTarget, *ShaderInfo);
	}
}

} // namespace UE::IoStore::Private

