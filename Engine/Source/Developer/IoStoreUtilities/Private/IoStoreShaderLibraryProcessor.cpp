// Copyright Epic Games, Inc. All Rights Reserved.

#include "IoStoreShaderLibraryProcessor.h"

#include "Async/ParallelFor.h"
#include "IO/IoStore.h"
#include "IoStoreUtilitiesCore.h"
#include "Misc/FileHelper.h"
#include "Misc/ChunkDependencyInfo.h"
#include "Misc/ConfigCacheIni.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/LargeMemoryReader.h"
#include "Serialization/LargeMemoryWriter.h"
#include "Serialization/MemoryReader.h"
#include "ShaderCodeArchive.h"
#include "ShaderCompilerCore.h"
#include "IoStoreWriter.h"
#include "IShaderRuntime.h"
#include "IShaderRuntimeMaterializer.h"
#include "ShaderRuntimeRegistry.h"
#include "ShaderRuntimeCommon.h"
#include "IShaderRuntimeGroupCompression.h"
#include "HAL/IConsoleManager.h"
#include "RHIStrings.h"
#include "ShaderLibrary/EditorShaderCodeArchive.h"
#include "ShaderLibrary/ShaderCodeArchiveInternal.h"

#define IOSTORE_CPU_SCOPE(NAME) TRACE_CPUPROFILER_EVENT_SCOPE(IoStore##NAME);
#define IOSTORE_CPU_SCOPE_DATA(NAME, DATA) TRACE_CPUPROFILER_EVENT_SCOPE(IoStore##NAME);

namespace UE::IoStore::Private
{

static TAutoConsoleVariable<bool> CVarShaderLibraryPakChunkOverride(
	TEXT("r.ShaderCodeLibrary.PakChunkOverride"),
	false,
	TEXT("If true, shader library chunks are re-assigned with their asset-associations during packaging. Disabled by default.")
);

static TAutoConsoleVariable<bool> CVarShaderLibraryPakChunkOverrideDumpDebugInfo(
	TEXT("r.ShaderCodeLibrary.PakChunkOverride.DumpDebugInfo"),
	true, // @lh-todo - Keep this debug information on initially until the chunk override has been tested enough
	TEXT("If true, dumps a debug file for each pakchunk with information what shaders have been moved to a different pakchunk.\n")
	TEXT("Also requires `r.ShaderCodeLibrary.PakChunkOverride=true` or command line argument `-OverrideShaderChunks`.")
);

static TAutoConsoleVariable<bool> CVarShaderLibraryUploadCanonicalTableArtifacts(
	TEXT("r.ShaderCodeLibrary.UploadCanonicalTableArtifacts"),
	true,
	TEXT("If true, uploads the canonical materialization table as a build artifact for later freezing.")
);

static TAutoConsoleVariable<float> CVarShaderLibraryFrozenCanonicalTableStaleRatio(
	TEXT("r.ShaderCodeLibrary.FrozenCanonicalTableStaleRatio"),
	1.5f,
	TEXT("The actual/ideal ratio threshold for which the canonical table is considered stale")
);

static TAutoConsoleVariable<int32> CVarShaderLibraryDematerialization(
	TEXT("r.ShaderCodeLibrary.Dematerialization"),
	2,
	TEXT("Which shader libraries are dematerialized when packaging\n")
	TEXT(" 0: None\n")
	TEXT(" 1: Libraries listed under [ShaderCodeLibrary.Dematerialization] Archives\n")
	TEXT(" 2: All")
);

static TAutoConsoleVariable<int32> CVarShaderLibraryFallback(
	TEXT("r.ShaderCodeLibrary.Fallback"),
	0,
	TEXT("Which dematerialized shader libraries also ship an untouched fallback twin\n")
	TEXT(" 0: None\n")
	TEXT(" 1: Libraries listed under [ShaderCodeLibrary.Fallback] Archives\n")
	TEXT(" 2: All dematerialized libraries")
);

static const TCHAR* GProjectPackagingSettingConfigSection = TEXT("/Script/UnrealEd.ProjectPackagingSettings");

// Returns false if the pak's `-platform=` matches an entry under
// [ShaderCodeLibrary.PakChunkOverride]:+IADShaderAssignmentDisabledPlatforms in GEngineIni; true otherwise.
// A `*` entry matches every platform.
// [ShaderCodeLibrary.PakChunkOverride]
// +IADShaderAssignmentDisabledPlatforms=Windows
static bool IsIADShaderAssignmentAllowed()
{
	FString TargetPlatformName;
	if (!FParse::Value(FCommandLine::Get(), TEXT("platform="), TargetPlatformName, false))
	{
		// No -platform= on the command line: nothing to match against, default allowed.
		return true;
	}

	TArray<FString> DisabledPlatforms;
	GConfig->GetArray(TEXT("ShaderCodeLibrary.PakChunkOverride"),
		TEXT("IADShaderAssignmentDisabledPlatforms"), DisabledPlatforms, GEngineIni);

	for (FString Platform : DisabledPlatforms)
	{
		Platform.TrimStartAndEndInline();
		if (Platform == TEXT("*") || Platform.Equals(TargetPlatformName, ESearchCase::IgnoreCase))
		{
			return false;
		}
	}
	return true;
}

// Returns true if the project being packaged is meant to generate chunks for the specified platform.
// Without chunks being generated, there is nothing to re-assign shader chunks to.
// This might even fail if attempting to re-assign shaders to a single large (> 4 GB) consecutive buffer.
static bool IsGenerateChunksEnabled(const FString& ProjectDir)
{
	FString PlatformIniName;
	if (!ProjectDir.IsEmpty() && FParse::Value(FCommandLine::Get(), TEXT("platform="), PlatformIniName, false))
	{
		FConfigFile PlatformIniFile;
		FConfigCacheIni::LoadExternalIniFile(PlatformIniFile, TEXT("Game"),
			*FPaths::EngineConfigDir(),
			*FPaths::Combine(ProjectDir, TEXT("Config/")),
			true, *PlatformIniName);
		bool bGenerateChunks = false;
		if (PlatformIniFile.GetBool(GProjectPackagingSettingConfigSection, TEXT("bGenerateChunks"), bGenerateChunks))
		{
			return bGenerateChunks;
		}
	}
	return false;
}

// Returns the configured container name to be used for on-demand shader library TOCs.
static FString GetPrimaryContainerForOnDemandShaderLibTOC()
{
	FString PrimaryContainerName;
	GConfig->GetString(TEXT("ShaderCodeLibrary.PakChunkOverride"), TEXT("PrimaryContainerForOnDemandShaderLibTOC"), PrimaryContainerName, GEngineIni);
	return PrimaryContainerName;
}

// Returns the configured container name to receive shader code redirected away from IAD containers
// Empty when not configured -- callers fall back to the chunk0 container.
static FString GetPrimaryContainerForIADShaderCodeRedirect()
{
	FString PrimaryContainerName;
	GConfig->GetString(TEXT("ShaderCodeLibrary.PakChunkOverride"), TEXT("PrimaryContainerForIADShaderCodeRedirect"), PrimaryContainerName, GEngineIni);
	return PrimaryContainerName;
}

// Returns true if shader code chunk override is enabled, via CVar `r.ShaderCodeLibrary.PakChunkOverride` or commandline `-OverrideShaderChunks`.
// This also requires that the project being packaged is configured to generate chunks, i.e. `[/Script/UnrealEd.ProjectPackagingSettings]:bGenerateChunks=True`.
// DLC is excluded via checking -CreateDLCContainer=<plugin> commandline option.
// -NoOverrideShaderChunks is an explicit opt-out for flows the override pipeline does not support.
static bool IsChunkOverrideEnabled(const FString& ProjectDir)
{
	FString DLCPluginPath;
	if (FParse::Value(FCommandLine::Get(), TEXT("CreateDLCContainer="), DLCPluginPath)
		|| FParse::Param(FCommandLine::Get(), TEXT("NoOverrideShaderChunks")))
	{
		return false;
	}
	if (IsGenerateChunksEnabled(ProjectDir))
	{
		const bool bIsChunkOverrideEnabledByCmdLine = FParse::Param(FCommandLine::Get(), TEXT("OverrideShaderChunks"));
		return bIsChunkOverrideEnabledByCmdLine || CVarShaderLibraryPakChunkOverride.GetValueOnAnyThread();
	}
	return false;
}

static bool IsChunkOverrideDebugEnabled()
{
	return CVarShaderLibraryPakChunkOverrideDumpDebugInfo.GetValueOnAnyThread();
}

// Returns whether shader group compression is enabled for the specified container target chunk.
// Defaults to true, but some platforms only allow it for selected chunks.
static bool ShouldCompressShaderGroups(FStringView ContainerTargetChunkName, const FString& InProjectDir)
{
	struct FShaderGroupCompressionConfig
	{
		FShaderGroupCompressionConfig(const FString& ProjectDir)
		{
			FString PlatformIniName;
			if (!ProjectDir.IsEmpty() && FParse::Value(FCommandLine::Get(), TEXT("platform="), PlatformIniName, false))
			{
				FConfigFile PlatformIniFile;
				FConfigCacheIni::LoadExternalIniFile(PlatformIniFile, TEXT("Game"),
					*FPaths::EngineConfigDir(),
					*FPaths::Combine(ProjectDir, TEXT("Config/")),
					true, *PlatformIniName);
				if (PlatformIniFile.GetBool(GProjectPackagingSettingConfigSection, TEXT("bFilterShaderGroupCompression"), bIsFiltered) && bIsFiltered)
				{
					PlatformIniFile.GetArray(GProjectPackagingSettingConfigSection, TEXT("FilteredShaderGroupCompressionContainers"), FilteredContainerNames);
				}
			}
		}

		bool bIsFiltered = false;
		TArray<FString> FilteredContainerNames;
	};

	// Compress shader groups if filtering is disabled or if the container chunk name is included in the list of filtered containers
	static FShaderGroupCompressionConfig ShaderGroupCompressionConfig(InProjectDir);
	return !ShaderGroupCompressionConfig.bIsFiltered || ShaderGroupCompressionConfig.FilteredContainerNames.Contains(ContainerTargetChunkName);
}

enum class EShaderLibrarySelection
{
	None,
	Select,
	All
};

struct FShaderLibrarySelectionConfig
{
	FShaderLibrarySelectionConfig(const TAutoConsoleVariable<int32>& CVar, const TCHAR* Section)
	{
		Mode = static_cast<EShaderLibrarySelection>(FMath::Clamp(CVar.GetValueOnAnyThread(), 0, 2));
		GConfig->GetArray(Section, TEXT("Archives"), Archives, GEngineIni);

		if (Mode == EShaderLibrarySelection::Select && Archives.IsEmpty())
		{
			UE_LOGF(LogIoStore, Warning, "[%ls] selects archives but its Archives list is empty, nothing is selected", Section);
		}
	}

	bool Selects(const FString& ArchiveName) const
	{
		switch (Mode)
		{
		case EShaderLibrarySelection::Select:
			return Matches(ShaderCodeArchive::GetBaseLibraryName(ArchiveName));
		case EShaderLibrarySelection::All:
			return true;
		default:
			return false;
		}
	}

	bool Matches(const FString& ArchiveName) const
	{
		for (const FString& Pattern : Archives)
		{
			if (ArchiveName.MatchesWildcard(Pattern, ESearchCase::IgnoreCase))
			{
				return true;
			}
		}

		return false;
	}

	/** Which archives are selected */
	EShaderLibrarySelection Mode = EShaderLibrarySelection::None;

	/** Archive name patterns selected under Select */
	TArray<FString> Archives;
};

static const FShaderLibrarySelectionConfig& GetShaderLibraryDematerializationConfig()
{
	static FShaderLibrarySelectionConfig Config(CVarShaderLibraryDematerialization, TEXT("ShaderCodeLibrary.Dematerialization"));

	return Config;
}

static const FShaderLibrarySelectionConfig& GetShaderLibraryFallbackConfig()
{
	static FShaderLibrarySelectionConfig Config(CVarShaderLibraryFallback, TEXT("ShaderCodeLibrary.Fallback"));

	return Config;
}

static bool ShouldDematerializeArchive(const FString& ArchiveName)
{
	return GetShaderLibraryDematerializationConfig().Selects(ArchiveName);
}

// Loads an *.assetinfo.json text file either from local file system or Zen store.
static bool LoadShaderAssetInfo(const FString& Filename, FCookedPackageStore* PackageStore, FShaderMapAssetAssociations& OutShaderCodeToAssets)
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

	TSharedPtr<FJsonValue> AssetInfoArrayValue = JsonObject->GetFieldUntyped(FStringView(TEXT("ShaderCodeToAssets")));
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
			TSharedPtr<FJsonValue> ShaderMapHashJson = Pair->GetFieldUntyped(FStringView(TEXT("ShaderMapHash")));
			if (!ShaderMapHashJson.IsValid())
			{
				continue;
			}
			FShaderHash ShaderMapHash;
			ShaderMapHash.FromString(ShaderMapHashJson->AsString());

			TSharedPtr<FJsonValue> AssetPathsArrayValue = Pair->GetFieldUntyped(FStringView(TEXT("Assets")));
			if (!AssetPathsArrayValue.IsValid())
			{
				continue;
			}

			TArray<TSharedPtr<FJsonValue>> AssetPathsArray = AssetPathsArrayValue->AsArray();
			for (int32 IdxAsset = 0, NumAssets = AssetPathsArray.Num(); IdxAsset < NumAssets; ++IdxAsset)
			{
				const FName AssetName = FName(*AssetPathsArray[IdxAsset]->AsString());
				OutShaderCodeToAssets.FindOrAddAsset(AssetName, ShaderMapHash);
			}
		}
	}
	return true;
}

#if WITH_EDITORONLY_DATA

// Loads a *.stinfo binary file either from local file system or Zen store.
static bool LoadShaderTypeInfo(const FString& Filename, FCookedPackageStore* PackageStore, TArray<FSerializedShaderArchive::FShaderTypeHashes>& OutShaderTypes)
{
	TArray<uint8> FileData;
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
		FileData.Append(Buffer.ValueOrDie().GetData(), (int32)Buffer.ValueOrDie().GetSize());
	}
	else
	{
		if (!FFileHelper::LoadFileToArray(FileData, *Filename))
		{
			return false;
		}
	}

	FMemoryReaderView MemoryReader(FMemoryView(FileData.GetData(), FileData.NumBytes()));
	MemoryReader << OutShaderTypes;

	return true;
}

#endif // WITH_EDITORONLY_DATA

// Stores the shader code of all serialized shaders as a single flat buffer.
// This is the final format of serialized shaders when they are written to or read from a *.ushaderbytecode file.
class FSerializedShaderArchiveBuffer : public FSerializedShaderArchive
{
	// Pointer to the original target file. This can be re-assigned when the IoStore shader library is generated during packaging.
	const FContainerTargetFile* TargetFile = nullptr;
	FIoBuffer LibraryBuffer;
	int64 OffsetToShaderCode = 0;

public:
	// 8 GiB sanity ceiling on monolithic flat shader code; beyond this the build will LOG Error and drop shaders.
	static constexpr int64 MaxFlatShaderCodeSize = 8ll * 1024 * 1024 * 1024;

	bool LoadFromIoBuffer(FIoBuffer&& InBuffer)
	{
		LibraryBuffer = MoveTemp(InBuffer);

		// Serialize shader archive header and store offset to start of shader code payload
		FLargeMemoryReader LibraryAr(LibraryBuffer.GetData(), LibraryBuffer.GetSize());
		if (!FSerializedShaderArchive::SerializeHeaderVersion(LibraryAr))
		{
			if (LibraryAr.IsError())
			{
				UE_LOGF(LogIoStore, Error, "Failed to serialize header version from ShaderCodeArchive. Archive is malformed.");
			}
			else
			{
				UE_LOGF(LogIoStore, Error, "Failed to serialize header version from ShaderCodeArchive. Serialization failure.");
			}
			return false;
		}
		LibraryAr << *this;
		OffsetToShaderCode = LibraryAr.Tell();

		return true;
	}

	// Loads the shader library buffer either from package store or from local file.
	bool LoadFromTargetFile(const TCHAR* InFilename, const FContainerTargetFile* InTargetFile, FCookedPackageStore* PackageStore)
	{
		check(InTargetFile);
		TargetFile = InTargetFile;

		if (PackageStore && PackageStore->HasZenStoreClient() && InTargetFile->ChunkId.IsValid())
		{
			// Load serialized shaders from IoChunk with Id that was generated from an incremental cook.
			// We don't have to deal with generating this ChunkId here, it's just an opaque token that was assigned to the target file.
			TIoStatusOr<FIoBuffer> ReadChunkResult = PackageStore->ReadChunk(InTargetFile->ChunkId);
			if (!ReadChunkResult.IsOk())
			{
				UE_LOGF(LogIoStore, Error,
					"Missing shader code libary ChunkId. ChunkId = '%ls'. InFilename = '%ls'. IOStatus = '%ls'.",
					*LexToString(InTargetFile->ChunkId), InFilename ? InFilename : TEXT("<nullptr>"),
					*ReadChunkResult.Status().ToString());
				return false;
			}
			return LoadFromIoBuffer(ReadChunkResult.ConsumeValueOrDie());
		}
		else
		{
			// Load serialized shaders from local file.
			TUniquePtr<FArchive> LibraryAr(IFileManager::Get().CreateFileReader(InFilename));
			if (!LibraryAr)
			{
				UE_LOGF(LogIoStore, Error, "Missing shader code library file '%ls'.", InFilename);
				return false;
			}

			FIoBuffer IntermediateLibraryBuffer(LibraryAr->TotalSize());
			LibraryAr->Serialize(IntermediateLibraryBuffer.GetData(), IntermediateLibraryBuffer.GetSize());
			return LoadFromIoBuffer(MoveTemp(IntermediateLibraryBuffer));
		}
	}

#if WITH_EDITORONLY_DATA
	bool LoadFromEditorArchive(FEditorShaderCodeArchive& ShaderCodeArchive)
	{
		// Copy editor archive to this archive
		TArray64<uint8> FlatShaderCode;
		bool bRanOutOfRoom = false;
		constexpr int64 kNoShaderCountLimit = -1;
		ShaderCodeArchive.CopyToArchiveAndClear(*this, FlatShaderCode, bRanOutOfRoom, MaxFlatShaderCodeSize, kNoShaderCountLimit, ECookShaderLibrarySource::CurrentCook);
		if (bRanOutOfRoom)
		{
			return false;
		}

		// Write header
		FLargeMemoryWriter HeaderWriter;
		const bool bSerializeVersionSucceeded = FSerializedShaderArchive::SerializeHeaderVersion(HeaderWriter);
		check(bSerializeVersionSucceeded);
		HeaderWriter << *this;
		
		// Convert to flat IoBuffer
		LibraryBuffer = FIoBuffer(HeaderWriter.TotalSize() + FlatShaderCode.NumBytes());
		OffsetToShaderCode = HeaderWriter.TotalSize();

		FMemory::Memcpy(LibraryBuffer.GetData(), HeaderWriter.GetData(), HeaderWriter.TotalSize());
		FMemory::Memcpy(LibraryBuffer.GetData() + OffsetToShaderCode, FlatShaderCode.GetData(), FlatShaderCode.NumBytes());

		return true;
	}
#endif

	// Loads and decompresses the specified shader and appends it to the end of the output container.
	void DecompressShaderFromLibraryBuffer(int32 ShaderIndex, TArray<uint8>& OutDecompressedShader) const
	{
		const FShaderCodeEntry& Entry = ShaderEntries[ShaderIndex];
		FSerializedShaderArchive::DecompressShaderEntryAndAppend(Entry, GetShaderCodeDataStart() + Entry.Offset, OutDecompressedShader);
	}

	// Returns a pointer to the start of shader code payload to read from.
	const uint8* GetShaderCodeDataStart() const
	{
		return LibraryBuffer.GetData() + OffsetToShaderCode;
	}

	int64 GetTotalShaderCodeSize() const
	{
		int64 Total = 0;
		for (const FShaderCodeEntry& Entry : ShaderEntries)
		{
			Total += Entry.GetUncompressedSize();
		}
		return Total;
	}

	void RebuildFromUncompressedShaders(const TConstArrayView<TArray<uint8>>& Shaders)
	{
		check(Shaders.Num() == ShaderEntries.Num());

		// Compute new offsets and total size
		int64 TotalShaderBytes = 0;
		for (int32 i = 0; i < Shaders.Num(); i++)
		{
			ShaderEntries[i].Size = Shaders[i].Num();
			ShaderEntries[i].SetUncompressedSize(Shaders[i].Num());
			ShaderEntries[i].Offset = TotalShaderBytes;
			TotalShaderBytes += Shaders[i].Num();
		}

		// Serialize header to compute its size
		TArray<uint8> HeaderData;
		{
			FMemoryWriter HeaderAr(HeaderData);
			Serialize(HeaderAr);
		}

		// Rebuild flat buffer: header + shader code
		const int64 NewBufferSize = HeaderData.Num() + TotalShaderBytes;
		FIoBuffer NewBuffer(NewBufferSize);
		uint8* Dest = NewBuffer.GetData();

		FMemory::Memcpy(Dest, HeaderData.GetData(), HeaderData.Num());
		Dest += HeaderData.Num();

		for (const TArray<uint8>& Shader : Shaders)
		{
			FMemory::Memcpy(Dest, Shader.GetData(), Shader.Num());
			Dest += Shader.Num();
		}

		LibraryBuffer = MoveTemp(NewBuffer);
		OffsetToShaderCode = HeaderData.Num();
	}

	TConstArrayView64<uint8> GetShaderCodeView() const
	{
		return TConstArrayView64<uint8>(GetShaderCodeDataStart(), static_cast<int64>(LibraryBuffer.GetSize()) - OffsetToShaderCode);
	}

	// Returns the container target file this archive was loaded from.
	FORCEINLINE const FContainerTargetFile* GetTargetFile() const
	{
		return TargetFile;
	}
};

static void ValidateAndLogShaderGroupStats(
	const FShaderLibraryNameInfo& LibraryNameInfo, const FIoStoreShaderCodeArchiveHeader& IoStoreLibraryHeader, const FSerializedShaderArchive& SerializedShaders)
{
	int64 TotalUncompressedSizeViaGroups = 0; // calculate total uncompressed size twice for a sanity check
	int64 TotalUncompressedSizeViaShaders = 0;
	int64 TotalIndividuallyCompressedSize = 0;
	int64 TotalGroupCompressedSize = 0;

	for (int32 IdxGroup = 0, NumGroups = IoStoreLibraryHeader.ShaderGroupEntries.Num(); IdxGroup < NumGroups; ++IdxGroup)
	{
		const FIoStoreShaderGroupEntry& Group = IoStoreLibraryHeader.ShaderGroupEntries[IdxGroup];
		TotalGroupCompressedSize += Group.CompressedSize;
		TotalUncompressedSizeViaGroups += Group.UncompressedSize;

		// now go via shaders
		for (uint32 IdxShaderInGroup = 0; IdxShaderInGroup < Group.NumShaders; ++IdxShaderInGroup)
		{
			int32 ShaderIndex = IoStoreLibraryHeader.ShaderIndices[Group.ShaderIndicesOffset + IdxShaderInGroup];
			const FShaderCodeEntry& IndividuallyCompressedShader = SerializedShaders.ShaderEntries[ShaderIndex];

			TotalIndividuallyCompressedSize += IndividuallyCompressedShader.Size;
			TotalUncompressedSizeViaShaders += IoStoreLibraryHeader.GetShaderUncompressedSize(ShaderIndex);
		}
	}

	checkf(TotalUncompressedSizeViaGroups == TotalUncompressedSizeViaShaders,
		TEXT("Sanity check failure: total uncompressed shader size differs if calculated via shader groups (%lld) or individual shaders (%lld)"),
		TotalUncompressedSizeViaGroups, TotalUncompressedSizeViaShaders
	);

	UE_LOGF(LogIoStore, Display,
		"%ls(%ls): Recompressed %d shaders as %d groups. Library size changed from %lld KB (%.2f : 1 ratio) to %lld KB (%.2f : 1 ratio), %.2f%% of previous.",
		*LibraryNameInfo.GetLibraryName(),
		*LibraryNameInfo.ShaderPlatformName.ToString(),
		SerializedShaders.ShaderEntries.Num(),
		IoStoreLibraryHeader.ShaderGroupEntries.Num(),
		TotalIndividuallyCompressedSize / 1024,
		TotalIndividuallyCompressedSize > 0 ? static_cast<double>(TotalUncompressedSizeViaShaders) / static_cast<double>(TotalIndividuallyCompressedSize) : 0.0,
		TotalGroupCompressedSize / 1024,
		TotalGroupCompressedSize > 0 ? static_cast<double>(TotalUncompressedSizeViaShaders) / static_cast<double>(TotalGroupCompressedSize) : 0.0,
		TotalIndividuallyCompressedSize > 0 ? 100.0 * static_cast<double>(TotalGroupCompressedSize) / static_cast<double>(TotalIndividuallyCompressedSize) : 0.0
	);
}

static bool ParseIoStoreShaderLibraryName(FShaderLibraryNameInfo& OutLibraryNameInfo, const TCHAR* InFilename)
{
	if (!OutLibraryNameInfo.ParseFromFilename(InFilename))
	{
		UE_LOGF(LogIoStore, Error, "Invalid shader code library filename '%ls'.", InFilename);
		return false;
	}
	return true;
}

FIoStoreShaderLibraryProcessor::FIoStoreShaderLibraryProcessor()
{
	// Explicit default constructor to ensure AllMonolithicShaderArchives and AllAssignedSerializedShaders need their full type declaration only in this file
}

FIoStoreShaderLibraryProcessor::~FIoStoreShaderLibraryProcessor()
{
	// Explicit default destructor to ensure AllMonolithicShaderArchives and AllAssignedSerializedShaders need their full type declaration only in this file
}

bool FIoStoreShaderLibraryProcessor::LoadSerializedShaders(
	const FContainerTargetFile& TargetFile, FSerializedShaderArchiveBuffer& OutSerializedShaders, bool bIncludeTypeInfo, FShaderLibraryNameInfo* OutNameInfo)
{
	const TCHAR* InFilename = *TargetFile.NormalizedSourcePath;

	// Convert shader format and platform name from *.ushaderbytecode filename
	FShaderLibraryNameInfo LibraryNameInfo;
	if (!ParseIoStoreShaderLibraryName(LibraryNameInfo, InFilename))
	{
		return false;
	}

	if (OutNameInfo)
	{
		*OutNameInfo = LibraryNameInfo;
	}

	// If this is a proxy target file, don't load anything and just return the output library name
	const bool bIsProxyTargetFile = FPathViews::GetPath(InFilename).IsEmpty();
	if (bIsProxyTargetFile)
	{
		return true;
	}

	// Load serialized shaders from *.ushaderbytecode file
	FCookedPackageStore* CurrentPackageStore = PackageStore;
	if (!OutSerializedShaders.LoadFromTargetFile(InFilename, &TargetFile, CurrentPackageStore))
	{
		return false;
	}

	if (CurrentPackageStore && !TargetFile.ChunkId.IsValid())
	{
		CurrentPackageStore = nullptr;
	}

	// Load *.assetinfo.json file for the specified input shader library and store its content in the ShaderMapAssetAssociations container
	{
		const FString AssetInfoFilename = FPaths::GetPath(InFilename) / LibraryNameInfo.GetAssetInfoFilename();
		if (!LoadShaderAssetInfo(AssetInfoFilename, CurrentPackageStore, OutSerializedShaders.GetShaderMapAssetAssociations()))
		{
			UE_LOGF(LogIoStore, Error, "Failed loading shader asset info file '%ls'", *AssetInfoFilename);
			return false;
		}
	}

#if WITH_EDITORONLY_DATA
	// Load *.stinfo file for the specified input shader library
	if (bIncludeTypeInfo)
	{
		const FString TypeInfoFilename = FPaths::GetPath(InFilename) / LibraryNameInfo.GetTypeInfoFilename();
		if (!LoadShaderTypeInfo(TypeInfoFilename, CurrentPackageStore, OutSerializedShaders.ShaderTypes))
		{
			UE_LOGF(LogIoStore, Error, "Failed loading shader type info file '%ls'", *TypeInfoFilename);
			return false;
		}
	}
#endif

	return true;
}

static TArray<uint8> DecompressGroupedShaders(
	const FIoStoreShaderCodeArchiveHeader& IoStoreLibraryHeader,
	const FIoStoreShaderGroupEntry& Group,
	const FSerializedShaderArchiveBuffer& SerializedShaders,
	int32& OutSmallestShaderInGroupByOrdinal)
{
	TArray<uint8> UncompressedGroupMemory;
	UncompressedGroupMemory.Reserve(Group.UncompressedSize);
	const uint64 UncompressedGroupMemoryPtr = reinterpret_cast<uint64>(UncompressedGroupMemory.GetData());

	int32 SmallestShaderInGroupByOrdinal = MAX_int32;

	{
		// Not worth to special-case for group size of 1 (by converting to copy) - such groups are very fast to decompress and recompress.
		const uint8* UncompressedShaderStart = UncompressedGroupMemory.GetData();
		for (uint32 IdxShaderInGroup = 0; IdxShaderInGroup < Group.NumShaders; ++IdxShaderInGroup)
		{
			const int32 ShaderIndex = IoStoreLibraryHeader.ShaderIndices[Group.ShaderIndicesOffset + IdxShaderInGroup];
			SmallestShaderInGroupByOrdinal = FMath::Min(SmallestShaderInGroupByOrdinal, ShaderIndex);
			const FIoStoreShaderCodeEntry& Shader = IoStoreLibraryHeader.ShaderEntries[ShaderIndex];

			checkf((reinterpret_cast<uint64>(UncompressedShaderStart) - UncompressedGroupMemoryPtr) == Shader.UncompressedOffsetInGroup,
				TEXT("Shader uncompressed offset in group does not agree with its actual placement: Shader.UncompressedOffsetInGroup=%llu, actual=%llu"),
				Shader.UncompressedOffsetInGroup, (reinterpret_cast<uint64>(UncompressedShaderStart) - UncompressedGroupMemoryPtr)
			);

			// Load and decompress the shader at the desired offset
			SerializedShaders.DecompressShaderFromLibraryBuffer(ShaderIndex, UncompressedGroupMemory);
			UncompressedShaderStart = UncompressedGroupMemory.GetData() + UncompressedGroupMemory.Num();
		}

		checkf((reinterpret_cast<uint64>(UncompressedShaderStart) - UncompressedGroupMemoryPtr) == Group.UncompressedSize,
			TEXT("Uncompressed shader group size does not agree with the actual results (Group.UncompressedSize=%u, actual=%llu)"),
			Group.UncompressedSize, (reinterpret_cast<uint64>(UncompressedShaderStart) - UncompressedGroupMemoryPtr));
	}

	OutSmallestShaderInGroupByOrdinal = SmallestShaderInGroupByOrdinal;

	return UncompressedGroupMemory;
}

struct FShaderRuntimeRuntimeGroupCompressionStats
{
	std::atomic<uint64> AccumulatedOriginal{0};
	std::atomic<uint64> AccumulatedRGC{0};
	std::atomic<uint64> AccumulatedUnclustered{0};
	std::atomic<uint64> AccumulatedClustered{0};
};

static void CompressShaderGroupRuntimes(
	IShaderRuntimeGroupCompression* GroupCompression,
	FIoStoreShaderCodeArchiveHeader& IoStoreLibraryHeader,
	FIoStoreShaderGroupEntry& Group,
	FShaderRuntimeRuntimeGroupCompressionStats& Stats,
	TArray<uint8>& UncompressedGroupMemory)
{
	/**
	 * Runtime group compression utilizes the underlying format to reduce the overall sizes of shaders,
	 * a notable difference with general compression is that this persists at runtime too after compression.
	 * 
	 * For example, for SM6/DXIL, the LLVM abbreviations are used to reduce function record overhead. Abbreviations
	 * are data-mined across the whole group to keep entropy somewhat consistent so Oodle has a nicer time. It's also
	 * worth noting that the final DXIL write creates byte-aligned records, which significantly helps compression. This
	 * is undone during Materialization.
	 */

	TArray<TArray<uint8>> Shaders;
	Shaders.SetNum(Group.NumShaders);
	
	// Split flat buffer into individual shaders using offsets
	for (uint32 IdxShader = 0; IdxShader < Group.NumShaders; ++IdxShader)
	{
		const int32 ShaderIndex = IoStoreLibraryHeader.ShaderIndices[Group.ShaderIndicesOffset + IdxShader];
		const uint32 Offset = IoStoreLibraryHeader.ShaderEntries[ShaderIndex].UncompressedOffsetInGroup;
		
		uint32 Size;
		if (IdxShader + 1 < Group.NumShaders)
		{
			const int32 NextShaderIndex = IoStoreLibraryHeader.ShaderIndices[Group.ShaderIndicesOffset + IdxShader + 1];
			Size = IoStoreLibraryHeader.ShaderEntries[NextShaderIndex].UncompressedOffsetInGroup - Offset;
		}
		else
		{
			Size = Group.UncompressedSize - Offset;
		}
		
		Shaders[IdxShader].Append(UncompressedGroupMemory.GetData() + Offset, Size);
	}

	// All entries to compress
	TArray<FShaderRuntimeGroupEntry> Entries;
	Entries.Reserve(Group.NumShaders);
	
	for (uint32 IdxShader = 0; IdxShader < Group.NumShaders; ++IdxShader)
	{
		const int32 ShaderIndex = IoStoreLibraryHeader.ShaderIndices[Group.ShaderIndicesOffset + IdxShader];
		
		FShaderRuntimeGroupEntry Entry;
		Entry.ByteCode = &Shaders[IdxShader];
		Entry.Frequency = static_cast<EShaderFrequency>(IoStoreLibraryHeader.ShaderEntries[ShaderIndex].Frequency);
		Entries.Add(Entry);
	}

	// Compression info
	// Disable fine-tuned variable bit rates, while it helps runtime sizes it unfortunately
	// increases entropy to the detriment of Oodle compression. Could be enabled later if we 
	// want more runtime memory savings.
	FShaderRuntimeGroupCompressionInfo CompressInfo;
	CompressInfo.FineTuneFVBR = false;
	CompressInfo.bSourceByteAlignedRecords = IsShaderRuntimeByteAlignmentEnabled();
	CompressInfo.bDestByteAlignedRecords = CompressInfo.bSourceByteAlignedRecords;
	
	// Compress all shaders in-place
	FShaderRuntimeGroup GroupInfo{ Entries };
	GroupCompression->CompressInPlace(GroupInfo, CompressInfo);

	// Flatten the output
	UncompressedGroupMemory.Reset();
	for (uint32 IdxShader = 0; IdxShader < Group.NumShaders; ++IdxShader)
	{
		const int32 ShaderIndex = IoStoreLibraryHeader.ShaderIndices[Group.ShaderIndicesOffset + IdxShader];
		IoStoreLibraryHeader.ShaderEntries[ShaderIndex].UncompressedOffsetInGroup = UncompressedGroupMemory.Num();
		UncompressedGroupMemory.Append(Shaders[IdxShader]);
	}

	// Stats
	Stats.AccumulatedOriginal += Group.UncompressedSize;
	Stats.AccumulatedRGC      += UncompressedGroupMemory.Num();
	
	Group.UncompressedSize = UncompressedGroupMemory.Num();
}

static void ClusterShaderGroup(
	IShaderRuntimeMaterializer* Materializer,
	FShaderRuntimeCanonicalTable* CanonicalTable,
	FIoStoreShaderCodeArchiveHeader& IoStoreLibraryHeader,
	FIoStoreShaderGroupEntry& Group,
	FShaderRuntimeRuntimeGroupCompressionStats& Stats,
	TArray<uint8>& UncompressedGroupMemory)
{
	TArray<TArray<uint8>> Shaders;
	Shaders.SetNum(Group.NumShaders);

	// Cluster each shader of the group, a shader left alone keeps its bytes
	bool bAnyClustered = false;
	for (uint32 IdxShader = 0; IdxShader < Group.NumShaders; ++IdxShader)
	{
		const int32 ShaderIndex = IoStoreLibraryHeader.ShaderIndices[Group.ShaderIndicesOffset + IdxShader];
		const FIoStoreShaderCodeEntry& Entry = IoStoreLibraryHeader.ShaderEntries[ShaderIndex];
		const uint32 Offset = Entry.UncompressedOffsetInGroup;

		uint32 Size;
		if (IdxShader + 1 < Group.NumShaders)
		{
			const int32 NextShaderIndex = IoStoreLibraryHeader.ShaderIndices[Group.ShaderIndicesOffset + IdxShader + 1];
			Size = IoStoreLibraryHeader.ShaderEntries[NextShaderIndex].UncompressedOffsetInGroup - Offset;
		}
		else
		{
			Size = Group.UncompressedSize - Offset;
		}

		// Must match the materialization side
		FShaderRuntimeMaterializationInfo Info;
		Info.Frequency = static_cast<EShaderFrequency>(Entry.Frequency);
		Info.bSourceByteAlignedRecords = IsShaderRuntimeByteAlignmentEnabled();
		Info.bDestByteAlignedRecords = IsShaderRuntimeByteAlignmentEnabled();

		const TConstArrayView<uint8> Source(UncompressedGroupMemory.GetData() + Offset, Size);
		if (Materializer->Cluster(Source, CanonicalTable, Info, Shaders[IdxShader]))
		{
			bAnyClustered = true;
		}
		else
		{
			Shaders[IdxShader].Append(Source.GetData(), Source.Num());
		}
	}

	// Nothing clustered, the group stays as it was
	Stats.AccumulatedUnclustered += UncompressedGroupMemory.Num();
	Stats.AccumulatedClustered += UncompressedGroupMemory.Num();
	if (!bAnyClustered)
	{
		return;
	}

	// Flatten the output
	UncompressedGroupMemory.Reset();
	for (uint32 IdxShader = 0; IdxShader < Group.NumShaders; ++IdxShader)
	{
		const int32 ShaderIndex = IoStoreLibraryHeader.ShaderIndices[Group.ShaderIndicesOffset + IdxShader];
		IoStoreLibraryHeader.ShaderEntries[ShaderIndex].UncompressedOffsetInGroup = UncompressedGroupMemory.Num();
		UncompressedGroupMemory.Append(Shaders[IdxShader]);
	}

	Stats.AccumulatedClustered -= Group.UncompressedSize;
	Stats.AccumulatedClustered += UncompressedGroupMemory.Num();
	Group.UncompressedSize = UncompressedGroupMemory.Num();
}

static bool PrecomputeShaderGroupContainerHashes(
	IShaderRuntimeMaterializer* Materializer,
	FShaderRuntimeCanonicalTable* CanonicalTable,
	const FIoStoreShaderCodeArchiveHeader& IoStoreLibraryHeader,
	const FIoStoreShaderGroupEntry& Group,
	TArray<uint8>& UncompressedGroupMemory)
{
	bool bAnyFailed = false;

	for (uint32 GroupShaderIdx = 0; GroupShaderIdx < Group.NumShaders; ++GroupShaderIdx)
	{
		const int32 ShaderIndex = IoStoreLibraryHeader.ShaderIndices[Group.ShaderIndicesOffset + GroupShaderIdx];
		const FIoStoreShaderCodeEntry& Entry = IoStoreLibraryHeader.ShaderEntries[ShaderIndex];
		const uint32 Offset = Entry.UncompressedOffsetInGroup;

		uint32 Size;
		if (GroupShaderIdx + 1 < Group.NumShaders)
		{
			const int32 NextShaderIndex = IoStoreLibraryHeader.ShaderIndices[Group.ShaderIndicesOffset + GroupShaderIdx + 1];
			Size = IoStoreLibraryHeader.ShaderEntries[NextShaderIndex].UncompressedOffsetInGroup - Offset;
		}
		else
		{
			Size = Group.UncompressedSize - Offset;
		}

		// Must match materialization side
		FShaderRuntimeMaterializationInfo Info;
		Info.bSourceByteAlignedRecords = IsShaderRuntimeByteAlignmentEnabled();
		Info.Frequency = static_cast<EShaderFrequency>(Entry.Frequency);

		// Precompute in place
		if (!Materializer->PrecomputeContainerHash(TArrayView<uint8>(UncompressedGroupMemory.GetData() + Offset, Size), CanonicalTable, Info))
		{
			UE_LOGF(LogIoStore, Error, "Failed to precompute the container hash of shader %d (hash %ls, frequency %d)", ShaderIndex, *IoStoreLibraryHeader.ShaderHashes[ShaderIndex].ToString(), static_cast<int32>(Entry.Frequency));
			bAnyFailed = true;
		}
	}

	return !bAnyFailed;
}

static TArray<uint8> CompressShaderGroup(
	const uint8* UncompressedGroupMemory,
	const FIoStoreShaderGroupEntry& Group,
	FOodleDataCompression::ECompressor InOodleCompressor,
	FOodleDataCompression::ECompressionLevel InOodleLevel)
{
	// Get size estimate for compressed group to allocate memory
	int64 CompressedGroupSize = 0;
	ShaderCodeArchive::CompressShaderWithOodle(nullptr, CompressedGroupSize, UncompressedGroupMemory, Group.UncompressedSize, InOodleCompressor, InOodleLevel);
	checkf(CompressedGroupSize > 0, TEXT("CompressedGroupSize estimate seems wrong (%lld)"), CompressedGroupSize);
	checkf(CompressedGroupSize <= MAX_int32, TEXT("CompressedGroupSize exceeded limit of signed integer (%lld)"), CompressedGroupSize);

	// Now compress shader group
	TArray<uint8> CompressedGroupMemory;
	CompressedGroupMemory.SetNumUninitialized(static_cast<int32>(CompressedGroupSize));
	const bool bCompressed = ShaderCodeArchive::CompressShaderWithOodle(CompressedGroupMemory.GetData(), CompressedGroupSize, UncompressedGroupMemory, Group.UncompressedSize, InOodleCompressor, InOodleLevel);
	checkf(bCompressed, TEXT("We could not compress the shader group after providing an estimated memory."));

	// Now reduce the output memory to its actual compressed size, since we had to over estimate the allocation. We don't have to shrink the capacity to avoid re-allocating memory.
	CompressedGroupMemory.SetNum(CompressedGroupSize, EAllowShrinking::No);

	return CompressedGroupMemory;
}

static void DematerializeArchiveShaders(
	IShaderRuntimeMaterializer* Materializer,
	FShaderRuntimeCanonicalTable* CanonicalTable,
	const FSerializedShaderArchiveBuffer& SourceSerializedShaders,
	FSerializedShaderArchiveBuffer& DestSerializedShaders)
{
	// Just use all cores
	const int32 NumWorkers = FMath::Max(1, FPlatformMisc::NumberOfCores());

	// All dematerialized shaders
	TArray<TArray<uint8>> DematerializedShaders;
	DematerializedShaders.SetNum(SourceSerializedShaders.ShaderEntries.Num());
	
	volatile int32 ShaderHead = 0;
	ParallelFor(NumWorkers, [&](int32)
	{
		while (true)
		{
			const int32 ShaderIndex = FPlatformAtomics::InterlockedAdd(&ShaderHead, 1);
			
			// Out of jobs?
			if (ShaderIndex >= SourceSerializedShaders.ShaderEntries.Num())
			{
				break;
			}

			// Decompress archive
			TArray<uint8> DecompressedShader;
			SourceSerializedShaders.DecompressShaderFromLibraryBuffer(ShaderIndex, DecompressedShader);

			// Always produce byte aligned records
			FShaderRuntimeMaterializationInfo Info;
			Info.bDestByteAlignedRecords = IsShaderRuntimeByteAlignmentEnabled();
			Info.Frequency = SourceSerializedShaders.ShaderEntries[ShaderIndex].GetFrequency();

			// Dematerialize against the table
			Materializer->Dematerialize(
				DecompressedShader, 
				CanonicalTable, Info,
				DematerializedShaders[ShaderIndex]
			);
		}
	});

	// Rebuild shaders from dematerialized
	DestSerializedShaders = SourceSerializedShaders;
	DestSerializedShaders.RebuildFromUncompressedShaders(DematerializedShaders);
}

bool FIoStoreShaderLibraryProcessor::ConvertToIoStoreShaderLibrary(FContainerTargetFile& TargetFile, const FSerializedShaderArchiveBuffer& SourceSerializedShaders, const FString& ProjectDir, const FString* FallbackOfChunkName)
{
	const TCHAR* InFilename = *TargetFile.NormalizedSourcePath;

	// Convert shader format and platform name from *.ushaderbytecode filename
	FShaderLibraryNameInfo LibraryNameInfo;
	if (!ParseIoStoreShaderLibraryName(LibraryNameInfo, InFilename))
	{
		return false;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*LibraryNameInfo.GetLibraryName());

	const EShaderPlatform LibraryPlatform = ShaderFormatToLegacyShaderPlatform(LibraryNameInfo.ShaderFormatName);

	// Dematerialize all tables against its canonical table, if any. Fallback twins and unselected archives ship as cooked
	FSerializedShaderArchiveBuffer SerializedShaders;
	const FSharedMaterializationContext* Ctx = nullptr;
	if (!FallbackOfChunkName && ShouldDematerializeArchive(LibraryNameInfo.ChunkName))
	{
		Ctx = SharedCanonicalTables.Find(LibraryPlatform);
	}
	if (Ctx)
	{
		const int32 NumShaders = SourceSerializedShaders.ShaderEntries.Num();
		const int64 OriginalSize = SourceSerializedShaders.GetTotalShaderCodeSize();
		
		UE_LOGF(LogIoStore, Display, "Dematerializing %d shaders for '%ls'", NumShaders, *LibraryNameInfo.GetLibraryName());
		
		// Demat against shipping table (frozen or local)
		DematerializeArchiveShaders(Ctx->Materializer, Ctx->CanonicalTable, SourceSerializedShaders, SerializedShaders);
		const int64 ShippingSize = SerializedShaders.GetTotalShaderCodeSize();
		
		// If using frozen table, also demat against local for comparison
		if (Ctx->bUsingFrozenTable && Ctx->LocalCanonicalTable)
		{
			FSerializedShaderArchiveBuffer LocalDemat;
			DematerializeArchiveShaders(Ctx->Materializer, Ctx->LocalCanonicalTable, SourceSerializedShaders, LocalDemat);
			const int64 LocalSize = LocalDemat.GetTotalShaderCodeSize();
			
			const float FrozenRatio = OriginalSize > 0 ? 100.0f * static_cast<float>(ShippingSize) / OriginalSize : 100.0f;
			const float LocalRatio  = OriginalSize > 0 ? 100.0f * static_cast<float>(LocalSize) / OriginalSize : 100.0f;
			const float Staleness   = LocalSize > 0 ? static_cast<float>(ShippingSize) / LocalSize : 1.0f;
			
			UE_LOGF(
				LogIoStore, Display, "  '%ls' Comparison: Original=%lldKB, Frozen=%lldKB (%.1f%%), Local=%lldKB (%.1f%%)",
				*LibraryNameInfo.GetLibraryName(),
				OriginalSize / 1024, 
				ShippingSize / 1024, 
				FrozenRatio, 
				LocalSize / 1024,
				LocalRatio
			);
			
			if (Staleness > CVarShaderLibraryFrozenCanonicalTableStaleRatio->GetFloat())
			{
				UE_LOGF(
					LogIoStore, Warning, "  Frozen canonical table is stale for '%ls', frozen is %.1f%% larger than local survey & dematerialization. Consider regenerating.",
					*LibraryNameInfo.GetLibraryName(), (Staleness - 1.0f) * 100.0f
				);
			}
		}
		else
		{
			const float Ratio = OriginalSize > 0 ? 100.0f * static_cast<float>(ShippingSize) / OriginalSize : 100.0f;
			UE_LOGF(
				LogIoStore, Display, "  '%ls' Comparison: Original=%lldKB, Dematerialized=%lldKB (%.1f%%)",
				*LibraryNameInfo.GetLibraryName(), OriginalSize / 1024, ShippingSize / 1024, Ratio
			);
		}
	}
	else
	{
		// TODO: Avoid copy
		SerializedShaders = SourceSerializedShaders;
	}

	// Create IoStore code archived for all serialized shaders. This will organize the shaders into groups.
	FIoStoreShaderCodeArchiveHeader IoStoreLibraryHeader;
	FIoStoreShaderCodeArchive::CreateIoStoreShaderCodeArchiveHeader(LibraryNameInfo.ShaderPlatformName, SerializedShaders, IoStoreLibraryHeader);
	if (Ctx)
	{
		IoStoreLibraryHeader.Flags |= EIoStoreShaderCodeArchiveFlags::Dematerialized;
	}
	checkf(SerializedShaders.ShaderEntries.Num() == IoStoreLibraryHeader.ShaderEntries.Num(), TEXT("IoStore header has different number of shaders (%d) than the original library (%d)"),
		IoStoreLibraryHeader.ShaderEntries.Num(), SerializedShaders.ShaderEntries.Num());
	checkf(SerializedShaders.ShaderMapEntries.Num() == IoStoreLibraryHeader.ShaderMapEntries.Num(), TEXT("IoStore header has different number of shadermaps (%d) than the original library (%d)"),
		IoStoreLibraryHeader.ShaderMapEntries.Num(), SerializedShaders.ShaderMapEntries.Num());

	// Load all the shaders, decompress them and recompress into groups. Each code chunk is shader group chunk now.
	// This also updates group's compressed size, the only value left to calculate.
	const int32 GroupCount = IoStoreLibraryHeader.ShaderGroupEntries.Num();
	CodeIoChunks.SetNum(GroupCount);
	
	// Is shader group compression for this container target file enabled? A twin follows the library it shadows
	const bool bCompressShaderGroup = ShouldCompressShaderGroups(FallbackOfChunkName ? *FallbackOfChunkName : LibraryNameInfo.ChunkName, ProjectDir);

	// Compute the library's own ChunkId once so it can be captured by the parallel lambda below.
	// This is the same value that will be assigned to TargetFile.ChunkId after the ParallelFor.
	const FIoChunkId LibraryChunkId = ShaderCodeArchive::GetShaderCodeArchiveChunkId(LibraryNameInfo.ChunkName, FName(LibraryNameInfo.GetFormatAndPlatformName()));

	// Runtime compression is optional, and only materialization undoes it
	IShaderRuntimeGroupCompression* RuntimeGroupCompression = nullptr;
	if (Ctx && IsShaderRuntimeGroupCompressionEnabled())
	{
		const EShaderPlatform ShaderPlatform = ShaderFormatToLegacyShaderPlatform(LibraryNameInfo.ShaderFormatName);
		if (IShaderRuntime* ShaderRuntime = FShaderRuntimeRegistry::Get().GetRuntime(ShaderPlatform))
		{
			if ((RuntimeGroupCompression = ShaderRuntime->GetGroupCompression()))
			{
				UE_LOGF(LogIoStore, Display, "Shader runtime group compression enabled");
			}
		}
	}
	
	FShaderRuntimeRuntimeGroupCompressionStats RuntimeStats;

	std::atomic<bool> bAnyContainerHashFailed{false};

	ParallelFor(CodeIoChunks.Num(),
		[this, &IoStoreLibraryHeader, RuntimeGroupCompression, &SerializedShaders, &RuntimeStats, bCompressShaderGroup, &LibraryChunkId, Ctx, &bAnyContainerHashFailed](int32 GroupIndex)
		{
			FIoStoreShaderGroupEntry& Group = IoStoreLibraryHeader.ShaderGroupEntries[GroupIndex];

			// Decompress all individual shaders of the current group
			int32 SmallestShaderInGroupByOrdinal = MAX_int32;
			TArray<uint8> UncompressedGroupMemory = DecompressGroupedShaders(IoStoreLibraryHeader, Group, SerializedShaders, SmallestShaderInGroupByOrdinal);
		
			// If supported, compress shader runtimes
			if (RuntimeGroupCompression)
			{
				CompressShaderGroupRuntimes(RuntimeGroupCompression, IoStoreLibraryHeader, Group, RuntimeStats, UncompressedGroupMemory);
			}

			// Clustering follows RGC so the expanded records can take the group's abbreviations
			if (Ctx != nullptr)
			{
				ClusterShaderGroup(Ctx->Materializer, Ctx->CanonicalTable, IoStoreLibraryHeader, Group, RuntimeStats, UncompressedGroupMemory);
			}

			// Precompute the container hashes, after RGC and clustering to stay compliant
			if (Ctx != nullptr && !PrecomputeShaderGroupContainerHashes(Ctx->Materializer, Ctx->CanonicalTable, IoStoreLibraryHeader, Group, UncompressedGroupMemory))
			{
				bAnyContainerHashFailed = true;
			}

			TArray<uint8> CompressedGroupMemory;
			uint32 CompressedGroupMemorySize = 0;
			if (bCompressShaderGroup)
			{
				// Now compress the whole group
				CompressedGroupMemory = CompressShaderGroup(UncompressedGroupMemory.GetData(), Group, this->ShaderOodleCompressor, this->ShaderOodleLevel);
				CompressedGroupMemorySize = static_cast<uint32>(CompressedGroupMemory.Num());
			}

			// Write out IoChunk for current shader group
			{
				FShaderGroupIoChunk& OutCodeIoChunk = this->CodeIoChunks[GroupIndex];
				// Fuse the content-based group hash with the library's ChunkId so that the same
				// shader group present in two different libraries produces distinct ChunkIds,
				// preventing collisions in the IoStore container. Both the code chunk and the
				// serialized header entry must use the same scoped id so the runtime can resolve them.
				const FIoChunkId ScopedChunkId = ShaderCodeArchive::GetLibraryScopedShaderGroupChunkId(IoStoreLibraryHeader.ShaderGroupIoHashes[GroupIndex], LibraryChunkId);
				OutCodeIoChunk.ChunkId = ScopedChunkId;
				IoStoreLibraryHeader.ShaderGroupIoHashes[GroupIndex] = ScopedChunkId;
				// This value is the load order factor for the group (the smaller, the more likely), that IoStore will use to sort the chunks.
				// We calculate it as the smallest shader index in the group, which shouldn't be bad. Arguably a better way would be to get the lowest-numbered shadermap that references _any_ shader in the group, 
				// but it's much, much slower to calculate and the resulting order would be likely the same/similar most of the time
				checkf(SmallestShaderInGroupByOrdinal >= 0 && SmallestShaderInGroupByOrdinal < IoStoreLibraryHeader.ShaderEntries.Num(), TEXT("SmallestShaderInGroupByOrdinal has an invalid value of %d (not within [0, %d) range as expected)"),
					SmallestShaderInGroupByOrdinal, IoStoreLibraryHeader.ShaderEntries.Num());
				OutCodeIoChunk.LoadOrderFactor = static_cast<uint32>(SmallestShaderInGroupByOrdinal);


				// Copy shader group payload into IoBuffer
				if (bCompressShaderGroup && CompressedGroupMemorySize < Group.UncompressedSize)
				{
					OutCodeIoChunk.CodeIoBuffer = FIoBuffer(CompressedGroupMemorySize);
					FMemory::Memcpy(OutCodeIoChunk.CodeIoBuffer.GetData(), CompressedGroupMemory.GetData(), CompressedGroupMemorySize);
					Group.CompressedSize = CompressedGroupMemorySize;
				}
				else
				{
					// store uncompressed (unlikely, but happens for a 200-byte sized shader that happens to get its own group)
					OutCodeIoChunk.CodeIoBuffer = FIoBuffer(Group.UncompressedSize);
					FMemory::Memcpy(OutCodeIoChunk.CodeIoBuffer.GetData(), UncompressedGroupMemory.GetData(), Group.UncompressedSize);
					Group.CompressedSize = Group.UncompressedSize;
				}
			}
		},
		EParallelForFlags::Unbalanced
	);
	
	// Debug stats
	if (RuntimeGroupCompression)
	{
		UE_LOGF(
			LogIoStore, Display,
			"Shader runtime group compression: %llu -> %llu bytes (%.1f%%)",
			RuntimeStats.AccumulatedOriginal.load(), RuntimeStats.AccumulatedRGC.load(),
			static_cast<float>(RuntimeStats.AccumulatedRGC.load()) / static_cast<float>(RuntimeStats.AccumulatedOriginal.load()) * 100.0f
		);
	}

	// Clustering figures, only when it changed anything
	if (RuntimeStats.AccumulatedClustered.load() != RuntimeStats.AccumulatedUnclustered.load())
	{
		UE_LOGF(
			LogIoStore, Display,
			"Shader runtime clustering: %llu -> %llu bytes (%.1f%%)",
			RuntimeStats.AccumulatedUnclustered.load(), RuntimeStats.AccumulatedClustered.load(),
			static_cast<float>(RuntimeStats.AccumulatedClustered.load()) / static_cast<float>(RuntimeStats.AccumulatedUnclustered.load()) * 100.0f
		);
	}

	// Failure to sign is a total failure
	if (bAnyContainerHashFailed)
	{
		UE_LOGF(LogIoStore, Fatal, "Precomputed container hash failed for '%ls'", *LibraryNameInfo.GetLibraryName());
	}

	// Calculate and log stats
	ValidateAndLogShaderGroupStats(LibraryNameInfo, IoStoreLibraryHeader, SerializedShaders);

	// Override IoChunk for shader library header.
	// The old ChunkId was for serialized shaders, but now we store FIoStoreShaderCodeArchive for this target file, so use a new ChunkId.
	// The name that generates the ChunkId (a hash rather) needs to match an exact name pattern that is later reconstructed when the pakchunk is mounted.
	// See FNamedShaderLibrary::OnPakFileMounted()
	{
		FLargeMemoryWriter IoStoreLibraryAr(0, true);
		FIoStoreShaderCodeArchive::SaveIoStoreShaderCodeArchive(IoStoreLibraryHeader, IoStoreLibraryAr);
		TargetFile.ChunkId = ShaderCodeArchive::GetShaderCodeArchiveChunkId(LibraryNameInfo.ChunkName, FName(LibraryNameInfo.GetFormatAndPlatformName()));
		TargetFile.SourceSize = static_cast<uint64>(IoStoreLibraryAr.TotalSize());
		TargetFile.SourceBuffer.Emplace(FIoBuffer(FIoBuffer::AssumeOwnership, IoStoreLibraryAr.ReleaseOwnership(), TargetFile.SourceSize));

		// Log the shader code archive name with its ChunkId, target filename, and the container it lands in
		UE_LOGF(LogIoStore, Display, "Save IoStoreShaderCodeArchive '%ls-%ls' with ChunkId '%ls' into container '%ls' for target file '%ls'",
			*LibraryNameInfo.ChunkName, *LibraryNameInfo.GetFormatAndPlatformName(), *LexToString(TargetFile.ChunkId),
			TargetFile.ContainerTarget ? *TargetFile.ContainerTarget->Name.ToString() : TEXT("<null>"),
			*TargetFile.NormalizedSourcePath);
	}

	// Return shadermaps: own hash and array of shader group IoChunk Ids
	{
		const int32 ShaderMapCount = IoStoreLibraryHeader.ShaderMapHashes.Num();
		CodeIoChunkMaps.SetNum(ShaderMapCount);
		ParallelFor(CodeIoChunkMaps.Num(),
			[this, &IoStoreLibraryHeader](int32 ShaderMapIndex)
			{
				FShaderGroupIoChunkMap& OutShaderMap = this->CodeIoChunkMaps[ShaderMapIndex];
				OutShaderMap.ShaderMapHash = IoStoreLibraryHeader.ShaderMapHashes[ShaderMapIndex];
				const FIoStoreShaderMapEntry& ShaderMapEntry = IoStoreLibraryHeader.ShaderMapEntries[ShaderMapIndex];
				int32 LookupIndexEnd = ShaderMapEntry.ShaderIndicesOffset + ShaderMapEntry.NumShaders;
				OutShaderMap.ShaderGroupChunkIds.Reserve(ShaderMapEntry.NumShaders); // worst-case, 1 group == 1 shader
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
	
	return true;
}

/**
 * Helper class to iterate over each target file of a specific chunk type in all container targets.
 * For a container with thousands of target files, there might only be a handful of ShaderCodeLibrary target files and we need to iterate through them in several passes.
 * So this class caches them and optionally sorts them to speed up iteration later on.
 */
class FContainerTargetFileIterator
{
	TArray<FContainerTargetFile*> CachedTargetFiles;

	/**
	 * Builds a map that maps from ChunkID to its depth in the chunk dependency tree.
	 * The depth of the root's ChunkID is 0. The depth of an arbitrary ChunkID in the tree is the number of links to traverse to travel from the root to the ChunkID.
	 */
	static void BuildChunkdIdToDependencyTreeDepthMap(const FChunkDependencyTreeNode& TreeNode, TMap<int32, int32>& OutChunkIdToTreeDepthMap, int32 TreeDepth = 0)
	{
		OutChunkIdToTreeDepthMap.Add(TreeNode.ChunkID) = TreeDepth;
		for (const FChunkDependencyTreeNode& ChildTreeNode : TreeNode.ChildNodes)
		{
			FContainerTargetFileIterator::BuildChunkdIdToDependencyTreeDepthMap(ChildTreeNode, OutChunkIdToTreeDepthMap, TreeDepth + 1);
		}
	}

public:
	FContainerTargetFileIterator() = default;

	FContainerTargetFileIterator(TConstArrayView<TUniquePtr<FContainerTargetSpec>> InContainerTargets, EContainerChunkType InChunkType)
	{
		ResetCache(InContainerTargets, InChunkType);
	}

	void ResetCache(TConstArrayView<TUniquePtr<FContainerTargetSpec>> InContainerTargets, EContainerChunkType InChunkType)
	{
		// Cache all target files for the input chunk type.
		CachedTargetFiles.Reset(CachedTargetFiles.Num());
		for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : InContainerTargets)
		{
			for (FContainerTargetFile& TargetFile : ContainerTarget->TargetFiles)
			{
				if (TargetFile.ChunkType == InChunkType)
				{
					CachedTargetFiles.Add(&TargetFile);
				}
			}
		}
	}

	/**
	 * Sorts this->CachedTargetFiles based on the dependency tree information in InContainerTargetToChunkDependencies.
	 * Each CachedTargetFile is sorted by its container's depth in the dependency tree, from root (depth 0) to leaf.
	 * When traversing the CachedTargetFiles in this order, we are therefore guaranteed to process the CachedTargetFiles
	 * in the container of a parent AssetManager Chunk before processing any in the container of a child AssetManager
	 * Chunk. Parent chunks are always loaded whenever child chunks are loaded. This allows us to remove shaders from
	 * child chunks based on the full knowledge of what shaders exist in their parent chunks.
	 */
	void SortByChunkDependency(const TMap<const FContainerTargetSpec*, FContainerChunkDependency>& InContainerTargetToChunkDependencies)
	{
		auto PrintCachedTargetFiles = [this]() -> FString
			{
				TStringBuilder<1024> OutString;
				for (const FContainerTargetFile* TargetFile : CachedTargetFiles)
				{
					OutString.Appendf(TEXT("\n  %s"), *TargetFile->NormalizedSourcePath);
				}
				return FString(OutString);
			};

		UE_LOGF(LogIoStore, Verbose, "SortByChunkDependency: Target files *before* sorting:%ls", *PrintCachedTargetFiles());

		if (UChunkDependencyInfo* DependencyInfo = GetMutableDefault<UChunkDependencyInfo>())
		{
			// Get chunk dependency tree to sort target files by their level in the tree hiearchy
			if (const FChunkDependencyTreeNode* ChunkDepTreeNode = DependencyInfo->GetOrBuildChunkDependencyGraph())
			{
				TMap<int32, int32> ChunkIdToTreeDepthMap;
				FContainerTargetFileIterator::BuildChunkdIdToDependencyTreeDepthMap(*ChunkDepTreeNode, ChunkIdToTreeDepthMap);

				auto FindChunkIdTreeDepthForTargetFile = [&InContainerTargetToChunkDependencies, &ChunkIdToTreeDepthMap](const FContainerTargetFile& TargetFile) -> int32
					{
						// TargetFiles that are not in a container (should be impossible, but not important to this algorithm)
						// or that are in a container which is not part of the AssetManager's chunk dependency tree (could be possible, depending on the project's config data)
						// can be processed in any order since they don't have parents. We arbitrarily process them first by setting their level to INDEX_NONE.
						int32 TreeDepth = INDEX_NONE;
						if (const FContainerChunkDependency* ContainerChunkDependency = InContainerTargetToChunkDependencies.Find(TargetFile.ContainerTarget))
						{
							if (const int32* OwnTreeDepth = ChunkIdToTreeDepthMap.Find(ContainerChunkDependency->ChunkId))
							{
								TreeDepth = *OwnTreeDepth;
							}
							// A container sorts below every chunk it dedups against. For tree members that is its own depth; for an IAD container it also
							// places it below the base BuildIADSplitPromotions added, whether the base shares its chunk id or sits deeper in the tree.
							for (int32 ChunkDependencyId : ContainerChunkDependency->ChunkDependencies)
							{
								if (const int32* ParentTreeDepth = ChunkIdToTreeDepthMap.Find(ChunkDependencyId))
								{
									TreeDepth = FMath::Max(TreeDepth, *ParentTreeDepth + 1);
								}
							}
						}
						return TreeDepth;
					};

				auto IsExternalTargetFile = [&InContainerTargetToChunkDependencies](const FContainerTargetFile& TargetFile) -> bool
					{
						const FContainerChunkDependency* ContainerChunkDependency = InContainerTargetToChunkDependencies.Find(TargetFile.ContainerTarget);
						return ContainerChunkDependency && ContainerChunkDependency->bIsExternalContainer;
					};

				// Use StableSort to prevent indeterminism during staging. At equal depth a resident container assigns before an
				// external one sharing its chunk id (pakchunk40 before pakchunk40iadshared), since the external one dedups against it.
				CachedTargetFiles.StableSort([&FindChunkIdTreeDepthForTargetFile, &IsExternalTargetFile](FContainerTargetFile& Lhs, FContainerTargetFile& Rhs) -> bool {
					const int32 LhsTreeDepth = FindChunkIdTreeDepthForTargetFile(Lhs);
					const int32 RhsTreeDepth = FindChunkIdTreeDepthForTargetFile(Rhs);
					if (LhsTreeDepth != RhsTreeDepth)
					{
						return LhsTreeDepth < RhsTreeDepth;
					}
					return !IsExternalTargetFile(Lhs) && IsExternalTargetFile(Rhs);
				});

				UE_LOGF(LogIoStore, Verbose, "SortByChunkDependency: Target files *after* sorting:%ls", *PrintCachedTargetFiles());
			}
		}
	}

	void ForEachTargetFile(const TFunction<void(FContainerTargetFile&)>& TargetFileCallback)
	{
		for (FContainerTargetFile* TargetFile : CachedTargetFiles)
		{
			TargetFileCallback(*TargetFile);
		}
	}
};

// Returns true if the specified target file refers to a Global shadermap library
static bool IsGlobalShaderLibraryPath(FStringView Path)
{
	return FPathViews::GetCleanFilename(Path).StartsWith(TEXT("ShaderArchive-Global-"));
}

static bool IsTargetFileGlobalShaderLibrary(const FContainerTargetFile& TargetFile)
{
	return IsGlobalShaderLibraryPath(TargetFile.NormalizedSourcePath);
}

// Generate shader chunk name from pakchunk.
// This needs to match the shader library name that will be loaded through IoStore when pakchunks are mounted at runtime.
// Format is "ShaderArchive-<PROJECT>_Chunk<ID>[<SUFFIX>]-<SHADERFORMAT>-<SHADERPLATFORM>", e.g. "ShaderArchive_Lyra_Chunk0-SF_VULKAN_SM6-VULKAN_SM6".
// ResolvedChunkId seeds the ID for named (non-numeric) pakchunks; the runtime seeds the same way from the pak chunk index.
static FString GetShaderChunkNameFromPakChunk(const FStringView& PakChunkName, const TCHAR* ProjectName, const TCHAR* InFormatAndPlatformName, int32 ResolvedChunkId = INDEX_NONE)
{
	int32 ChunkId = ResolvedChunkId;
	FString ChunkIdSuffix;
	if (!FShaderLibraryNameInfo::ParsePakChunkId(PakChunkName, ChunkId, ChunkIdSuffix) && ChunkId == INDEX_NONE)
	{
		ChunkId = 0;
	}
	else if (ResolvedChunkId != INDEX_NONE && ChunkId != ResolvedChunkId)
	{
		// The number in the name wins so the library name matches the runtime, which derives the pak chunk index from the same digits; the assigner id is still what stage uses elsewhere
		UE_LOGF(LogIoStore, Warning, "Container '%.*ls' parses to chunk id %d but the chunk assigner stamped %d; the library is named from %d", PakChunkName.Len(), PakChunkName.GetData(), ChunkId, ResolvedChunkId, ChunkId);
	}
	return FString::Printf(TEXT("ShaderArchive-%s_Chunk%d%s-%s"), ProjectName, ChunkId, *ChunkIdSuffix, InFormatAndPlatformName);
}

// Returns true if the chunk assigner flagged this container as Individual Asset Download (IAD) content.
// The flag is authored by the chunk assigner (ContainerChunk.IsIAD) and plumbed through the oplog / command
// line onto FContainerTargetSpec::bIsIAD.
static bool IsIADContainer(const FContainerTargetSpec& ContainerTarget)
{
	return ContainerTarget.bIsIAD;
}

// Returns true if the container is not guaranteed to be installed when the game runs, i.e. it is either
// flagged IAD by the assigner or carries the OnDemand container flag (which the assigner also drives, via
// ContainerChunk.IsOnDemand). Such containers have their shader library TOCs relocated into an installed
// container (see MoveShaderLibraryTOCsToInstalledContainers).
static bool IsOnDemandContainer(const FContainerTargetSpec& ContainerTarget)
{
	return ContainerTarget.bIsIAD || EnumHasAnyFlags(ContainerTarget.ContainerFlags, EIoContainerFlags::OnDemand);
}

// Returns true if the container is not guaranteed to be installed alongside its dependent chunks, so it must
// not act as a parent source during shadermap dedup. This covers on-demand/IAD containers plus "optional"
// containers. "optional" has no dedicated assigner flag yet, so it is still derived from the pakchunk name.
static bool IsExternalContainer(const FContainerTargetSpec& ContainerTarget)
{
	if (IsOnDemandContainer(ContainerTarget))
	{
		return true;
	}
	return ContainerTarget.Name.ToString().Contains(TEXT("optional"), ESearchCase::IgnoreCase);
}

// Returns true if the container's name doesn't parse to a numeric "pakchunk<N>" form.
static bool IsNonNumericPakChunkContainer(const FContainerTargetSpec& ContainerTarget)
{
	int32 ChunkId = INDEX_NONE;
	FString ChunkIdSuffix;
	return !FShaderLibraryNameInfo::ParsePakChunkId(ContainerTarget.Name.ToString(), ChunkId, ChunkIdSuffix);
}

// Returns the container's chunk ID as set by the chunk-assignment input, or INDEX_NONE if none was set.
// For non-numeric named pakchunks (e.g. "pakchunkFoo-..."), this is the only way to get a chunk ID
static int32 GetContainerChunkId(const FContainerTargetSpec& ContainerTarget)
{
	return ContainerTarget.ContainerChunkId != MAX_uint32 ? static_cast<int32>(ContainerTarget.ContainerChunkId) : INDEX_NONE;
}

// Returns true if cook emitted a ShaderCodeLibrary TargetFile destined for this container. False for monolithic cooks
static bool HasAnyShaderLibraryTargetFile(const FContainerTargetSpec& ContainerTarget)
{
	for (const FContainerTargetFile& TargetFile : ContainerTarget.TargetFiles)
	{
		if (TargetFile.ChunkType == EContainerChunkType::ShaderCodeLibrary)
		{
			return true;
		}
	}
	return false;
}

// Returns the chunk ID for a container if its on-demand-ness matches bOnDemandOnly, else INDEX_NONE.
// Chunk ID is preferred from the "pakchunk<N>" name; named pakchunks (e.g. pakchunkFooIad) don't
// have a parseable numeric id in the name, so fall back to the assigner-stamped ContainerChunkId.
static int32 GetConditionalChunkId(const FContainerTargetSpec& InContainerTarget, bool bOnDemandOnly)
{
	int32 ChunkId = INDEX_NONE;
	FString ChunkIdSuffix;
	if (!FShaderLibraryNameInfo::ParsePakChunkId(InContainerTarget.Name.ToString(), ChunkId, ChunkIdSuffix))
	{
		ChunkId = GetContainerChunkId(InContainerTarget);
	}
	const bool bIsOnDemandChunk = IsOnDemandContainer(InContainerTarget);
	return bIsOnDemandChunk == bOnDemandOnly ? ChunkId : INDEX_NONE;
}

// Matches a configured container reference (e.g. "pakchunk1") against a real container name (e.g. "pakchunk1-WindowsClient")
// with platform-suffix tolerance but no prefix ambiguity. Specifically:
//   "pakchunk1"  matches "pakchunk1" and "pakchunk1-WindowsClient" but NOT "pakchunk10" / "pakchunk100" / "pakchunk1optional".
// The configured name must equal the container name OR be followed by a '-' platform separator. Prevents the silent
// misconfiguration where a substring match would route shaders to "pakchunk10" when the user wrote "pakchunk1".
static bool DoesContainerNameMatchSpec(FStringView ContainerName, FStringView Spec)
{
	if (!ContainerName.StartsWith(Spec))
	{
		return false;
	}
	return ContainerName.Len() == Spec.Len() || ContainerName[Spec.Len()] == TEXT('-');
}

// Resolves the configured [ShaderCodeLibrary.PakChunkOverride]:PrimaryContainerForOnDemandShaderLibTOC name against the active container target list
// Returns nullptr when no primary is configured or the configured name doesn't resolve.
static FContainerTargetSpec* FindPrimaryContainerForOnDemandShaderLibTOC(TConstArrayView<TUniquePtr<FContainerTargetSpec>> ContainerTargets)
{
	const FString PrimaryContainerName = GetPrimaryContainerForOnDemandShaderLibTOC();
	if (!PrimaryContainerName.IsEmpty())
	{
		for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : ContainerTargets)
		{
			if (DoesContainerNameMatchSpec(ContainerTarget->Name.ToString(), PrimaryContainerName))
			{
				return ContainerTarget.Get();
			}
		}
	}
	return nullptr;
}

// Finds a non-IAD destination container for an IAD container's shader content. Order of preference:
//   1. The configured PrimaryContainerForOnDemandShaderLibTOC, if any (pre-resolved by caller).
//   2. A non-IAD container sharing the same chunk ID (e.g. pakchunk100 for pakchunk100iad).
//   3. The container with chunk ID 0 (always installed).
// Returns nullptr when none of the above exists. Shared by MoveShaderLibraryTOCsToInstalledContainers
// (TOC move) and BuildShaderAssignmentRedirects (code redirect) so both passes pick the same destination.
static FContainerTargetSpec* FindNonOnDemandContainerTarget(TConstArrayView<TUniquePtr<FContainerTargetSpec>> ContainerTargets,
	FContainerTargetSpec* PrimaryContainerForOnDemandShaderLibTOC, int32 InChunkId)
{
	if (PrimaryContainerForOnDemandShaderLibTOC)
	{
		return PrimaryContainerForOnDemandShaderLibTOC;
	}

	for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : ContainerTargets)
	{
		if (GetConditionalChunkId(*ContainerTarget, false) == InChunkId)
		{
			return ContainerTarget.Get();
		}
	}

	constexpr int32 kAlwaysInstalledChunkId = 0;
	for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : ContainerTargets)
	{
		if (GetConditionalChunkId(*ContainerTarget, false) == kAlwaysInstalledChunkId)
		{
			return ContainerTarget.Get();
		}
	}

	return nullptr;
}

// Finds the always-installed chunk0 container. Used as the unconditional destination for the named-pakchunk
// safety-net redirect and as the IAD-redirect fallback when no PrimaryContainerForIADShaderCodeRedirect is configured.
static FContainerTargetSpec* FindAlwaysInstalledContainer(TConstArrayView<TUniquePtr<FContainerTargetSpec>> ContainerTargets)
{
	constexpr int32 kAlwaysInstalledChunkId = 0;
	for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : ContainerTargets)
	{
		if (GetConditionalChunkId(*ContainerTarget, false) == kAlwaysInstalledChunkId)
		{
			return ContainerTarget.Get();
		}
	}
	return nullptr;
}

// Resolves the destination container for packages redirected out of IAD containers when IAD shader
// assignment is disabled. Preference order:
//   1. [ShaderCodeLibrary.PakChunkOverride]:PrimaryContainerForIADShaderCodeRedirect
//   2. The container with chunk ID 0
// Returns nullptr if neither resolves.
static FContainerTargetSpec* FindIADShaderRedirectDestination(TConstArrayView<TUniquePtr<FContainerTargetSpec>> ContainerTargets)
{
	const FString ConfiguredName = GetPrimaryContainerForIADShaderCodeRedirect();
	if (!ConfiguredName.IsEmpty())
	{
		for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : ContainerTargets)
		{
			if (DoesContainerNameMatchSpec(ContainerTarget->Name.ToString(), ConfiguredName))
			{
				// Reject external (IAD/Optional/OnDemand) destinations: they themselves get redirected away from
				// shader assignment, which would silently drop the shadermaps routed to them.
				if (IsExternalContainer(*ContainerTarget))
				{
					UE_LOGF(LogIoStore, Error,
						"Configured PrimaryContainerForIADShaderCodeRedirect '%ls' resolves to external container '%ls' "
						"External containers cannot be the destination. Falling back to chunk0.",
						*ConfiguredName, *ContainerTarget->Name.ToString());
					break;
				}
				return ContainerTarget.Get();
			}
		}

		// Proceed with the chunk0
		UE_LOGF(LogIoStore, Display,
			"Configured PrimaryContainerForIADShaderCodeRedirect '%ls' does not match any non-external container; falling back to chunk0.",
			*ConfiguredName);
	}

	return FindAlwaysInstalledContainer(ContainerTargets);
}

// Resolves the per-container FContainerTargetSpec::IADShaderRedirectContainer set by the chunk assigner to the resident base
// of a split IAD container, e.g. pakchunk40 for pakchunk40iadshared. Returns nullptr when no hint is set or it doesn't resolve to a non-external container.
static FContainerTargetSpec* FindIADShaderRedirectBase(TConstArrayView<TUniquePtr<FContainerTargetSpec>> ContainerTargets, const FContainerTargetSpec& IADContainer)
{
	const FString& HintName = IADContainer.IADShaderRedirectContainer;
	if (HintName.IsEmpty())
	{
		return nullptr;
	}

	for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : ContainerTargets)
	{
		if (DoesContainerNameMatchSpec(ContainerTarget->Name.ToString(), HintName))
		{
			return IsExternalContainer(*ContainerTarget) ? nullptr : ContainerTarget.Get();
		}
	}
	return nullptr;
}

// Redirect destination for an IAD container: its hinted base, else DefaultDestination (the global redirect container).
static FContainerTargetSpec* FindIADShaderRedirectDestinationForContainer(TConstArrayView<TUniquePtr<FContainerTargetSpec>> ContainerTargets,
	const FContainerTargetSpec& IADContainer, FContainerTargetSpec* DefaultDestination)
{
	if (IADContainer.IADShaderRedirectContainer.IsEmpty())
	{
		return DefaultDestination;
	}
	if (FContainerTargetSpec* Base = FindIADShaderRedirectBase(ContainerTargets, IADContainer))
	{
		return Base;
	}

	UE_LOGF(LogIoStore, Error,
		"IAD shader redirect container '%ls' for '%ls' does not match any non-external container; falling back to '%ls'.",
		*IADContainer.IADShaderRedirectContainer, *IADContainer.Name.ToString(), DefaultDestination ? *DefaultDestination->Name.ToString() : TEXT("<none>"));
	return DefaultDestination;
}

// Returns true if the target file's basename (filename without directory or extension) matches the canonical proxy name
// for the given container and format -- that is, "ShaderArchive-<Project>_Chunk<ContainerId>[Suffix]-<Format>" as produced
// by AddShaderLibraryHeaderToContainerTarget. Used by the override pipeline to distinguish a container's OWN canonical
// shader library entry from foreign sources that may have been redirected into the container by DefaultPakFileRules
static bool DoesTargetFileMatchCanonicalProxyName(const FContainerTargetFile& TargetFile, const FContainerTargetSpec& Container, const TCHAR* ProjectName, const FString& FormatAndPlatformName)
{
	const FString ExpectedProxyName = GetShaderChunkNameFromPakChunk(Container.Name.ToString(), ProjectName, *FormatAndPlatformName, GetContainerChunkId(Container));
	return FPathViews::GetBaseFilename(TargetFile.NormalizedSourcePath) == ExpectedProxyName;
}

// Adds a new container target file that acts as a proxy for shader libraries that are re-assigned to a new container target.
static FContainerTargetFile* AddShaderLibraryHeaderToContainerTarget(FContainerTargetSpec* ContainerTarget, const FStringView& PakChunkName, const TCHAR* ProjectName, const TCHAR* InFormatAndPlatformName)
{
	check(ContainerTarget);
	FContainerTargetFile& ShaderLibraryTargetFile = ContainerTarget->TargetFiles.AddDefaulted_GetRef();
	ShaderLibraryTargetFile.ContainerTarget = ContainerTarget;
	ShaderLibraryTargetFile.NormalizedSourcePath = GetShaderChunkNameFromPakChunk(PakChunkName, ProjectName, InFormatAndPlatformName, GetContainerChunkId(*ContainerTarget));
	ShaderLibraryTargetFile.ChunkType = EContainerChunkType::ShaderCodeLibrary;
	ShaderLibraryTargetFile.SourceSize = 0llu;
	ShaderLibraryTargetFile.ChunkId = FIoChunkId::InvalidChunkId;
	return &ShaderLibraryTargetFile;
}

// Returns true if the container target has any shader library target file of the specified format.
static bool HasContainerShaderLibraryFormat(const FContainerTargetSpec& InContainerTarget, FStringView InFormatAndPlatformName)
{
	for (const FContainerTargetFile& TargetFile : InContainerTarget.TargetFiles)
	{
		if (TargetFile.ChunkType == EContainerChunkType::ShaderCodeLibrary &&
			TargetFile.NormalizedSourcePath.Contains(InFormatAndPlatformName))
		{
			return true;
		}
	}
	return false;
}

// Returns the name of the project that is being packaged and all target shader-platform formats.
static bool GetPackagedProjectNameAndTargetFormats(TConstArrayView<TUniquePtr<FContainerTargetSpec>> InContainerTargets, FString& OutProjectName, FString& OutProjectDir, TArray<FString>& OutFormatAndPlatformNames)
{
	OutProjectName.Empty();
	OutProjectDir.Empty();
	OutFormatAndPlatformNames.Empty();

	// Read project name from command line, since FApp::GetProjectName() returns "UnrealPak" instead of the project that is being packaged and `-ProjectName=` is not a required command line argument.
	// The first command line argument is always the *.uproject filename.
	{
		FString ProjectFilename;
		const TCHAR* CmdLine = FCommandLine::GetOriginal();
		if (FParse::Token(CmdLine, ProjectFilename, false, TEXT(' ')))
		{
			OutProjectName = FPaths::GetBaseFilename(ProjectFilename);
			OutProjectDir = FPaths::GetPath(ProjectFilename);
		}
		else
		{
			return false;
		}
	}

	// Heuristic to find all shader formats relevant for the container targets.
	FContainerTargetFileIterator{ InContainerTargets, EContainerChunkType::ShaderCodeLibrary }
		.ForEachTargetFile([&OutProjectName, &OutFormatAndPlatformNames](FContainerTargetFile& TargetFile) -> void {
			FShaderLibraryNameInfo LibraryNameInfo;
			LibraryNameInfo.ParseFromFilename(*TargetFile.NormalizedSourcePath);
			OutFormatAndPlatformNames.AddUnique(LibraryNameInfo.GetFormatAndPlatformName());
		});

	return !OutProjectName.IsEmpty() && !OutFormatAndPlatformNames.IsEmpty();
}

static void DematerializeSurveyArchive(
	IShaderRuntimeMaterializer* Materializer,
	const FSerializedShaderArchiveBuffer& Archive,
	TArrayView<FShaderRuntimeCanonicalTable*> WorkerTables,
	int32 NumWorkers)
{
	// Just use all cores
	const int32 NumShaders = Archive.ShaderEntries.Num();
	
	volatile int32 ShaderHead = 0;
	ParallelFor(NumWorkers, [&](int32 WorkerIndex)
	{
		FShaderRuntimeCanonicalTable* Table = WorkerTables[WorkerIndex];
		while (true)
		{
			const int32 ShaderIndex = FPlatformAtomics::InterlockedAdd(&ShaderHead, 1);
			
			// Out of jobs?
			if (ShaderIndex >= NumShaders)
			{
				break;
			}

			// Decompress the shader
			TArray<uint8> Uncompressed;
			Archive.DecompressShaderFromLibraryBuffer(ShaderIndex, Uncompressed);

			FShaderRuntimeMaterializationInfo SurveyInfo;
			SurveyInfo.Frequency = Archive.ShaderEntries[ShaderIndex].GetFrequency();
			
			// Just throw away the dematerialization data, this is just a survey
			TArray<uint8> DematData;
			Materializer->Dematerialize(Uncompressed, Table, SurveyInfo, DematData);
		}
	});
}


static void SurveyClusterShapesArchive(
	IShaderRuntimeMaterializer* Materializer,
	FShaderRuntimeCanonicalTable* CommittedTable,
	const FSerializedShaderArchiveBuffer& Archive,
	TArrayView<FShaderRuntimeCanonicalTable*> WorkerTables,
	int32 NumWorkers)
{
	const int32 NumShaders = Archive.ShaderEntries.Num();

	volatile int32 ShaderHead = 0;
	ParallelFor(NumWorkers, [&](int32 WorkerIndex)
	{
		FShaderRuntimeCanonicalTable* Worker = WorkerTables[WorkerIndex];
		for (;;)
		{
			const int32 ShaderIndex = FPlatformAtomics::InterlockedAdd(&ShaderHead, 1);
			if (ShaderIndex >= NumShaders)
			{
				break;
			}

			TArray<uint8> Uncompressed;
			Archive.DecompressShaderFromLibraryBuffer(ShaderIndex, Uncompressed);

			// Same records the group pass will dematerialize to
			FShaderRuntimeMaterializationInfo Info;
			Info.Frequency = Archive.ShaderEntries[ShaderIndex].GetFrequency();
			Info.bDestByteAlignedRecords = IsShaderRuntimeByteAlignmentEnabled();

			Materializer->SurveyShapes(Uncompressed, CommittedTable, Worker, Info);
		}
	});
}

static bool IsShaderRuntimeClusteringEnabled()
{
	static const IConsoleVariable* ClusteringCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ShaderRuntime.Materializer.DXIL.Clustering"));

	return ClusteringCVar && ClusteringCVar->GetBool();
}

void FIoStoreShaderLibraryProcessor::BuildSharedMaterializationCanonicalTables(FContainerTargetFileIterator& TargetFileIterator, const FString& CookedDir, const FString& OutputDir)
{
	// Early out
	if (!IsShaderRuntimeMaterializationEnabled() || GetShaderLibraryDematerializationConfig().Mode == EShaderLibrarySelection::None)
	{
		return;
	}

	// Aggregate all valid platforms
	TSet<TPair<FName, EShaderPlatform>> Platforms;
	TargetFileIterator.ForEachTargetFile([&](FContainerTargetFile& TargetFile)
	{
		// Try to parse name, append if valid
		if (FShaderLibraryNameInfo NameInfo; ParseIoStoreShaderLibraryName(NameInfo, *TargetFile.NormalizedSourcePath))
		{
			if (const EShaderPlatform Platform = ShaderFormatToLegacyShaderPlatform(NameInfo.ShaderFormatName); Platform != SP_NumPlatforms && ShouldDematerializeArchive(NameInfo.ChunkName))
			{
				Platforms.Emplace(InPlace, NameInfo.ShaderFormatName, Platform);
			}
		}
	});

	// Just default to the core count
	const int32 NumWorkers = FMath::Max(1, FPlatformMisc::NumberOfCores());

	// Build canonical table per platform
	for (auto&& [PlatformName, Platform] : Platforms)
	{
		// Platform may not have a runtime, that's fine
		IShaderRuntime* Runtime = FShaderRuntimeRegistry::Get().GetRuntime(Platform);
		if (!Runtime)
		{
			continue;
		}
		
		// May not have materialization, also fine
		IShaderRuntimeMaterializer* Materializer = Runtime->GetMaterializer();
		if (!Materializer)
		{
			continue;
		}

		UE_LOGF(LogIoStore, Display, "Surveying all archives for platform %d with %d workers", static_cast<int32>(Platform), NumWorkers);
		
		TArray<FShaderRuntimeCanonicalTable*> WorkerTables;
		WorkerTables.SetNum(NumWorkers);
		
		// Create a table per worker
		for (int32 i = 0; i < NumWorkers; i++)
		{
			WorkerTables[i] = Materializer->CreateCanonicalTable();
		}

		// Survey archives matching this platform
		TargetFileIterator.ForEachTargetFile([&](FContainerTargetFile& TargetFile) 
		{
			FShaderLibraryNameInfo LibraryNameInfo;
			if (!ParseIoStoreShaderLibraryName(LibraryNameInfo, *TargetFile.NormalizedSourcePath))
			{
				return;
			}
				
			// Skip irrelevant archives
			if (ShaderFormatToLegacyShaderPlatform(LibraryNameInfo.ShaderFormatName) != Platform)
			{
				return;
			}

			// Unselected archives ship as cooked and stay out of the table
			if (!ShouldDematerializeArchive(LibraryNameInfo.ChunkName))
			{
				return;
			}

			// Dematerialize all assigned shaders
#if WITH_EDITORONLY_DATA
			if (TUniquePtr<FSerializedShaderArchiveBuffer> const* Assigned = AllAssignedSerializedShaders.Find(&TargetFile))
			{
				UE_LOGF(LogIoStore, Display, "  Surveying pre-assigned '%ls': %d shaders", *TargetFile.NormalizedSourcePath, (*Assigned)->ShaderEntries.Num());
				DematerializeSurveyArchive(Materializer, **Assigned, WorkerTables, NumWorkers);
				return;
			}
#endif
				
			// Dematerialize all pending shaders
			FShaderLibraryNameInfo FileNameInfo;
			FSerializedShaderArchiveBuffer SerializedShaders;
			if (LoadSerializedShaders(TargetFile, SerializedShaders, false, &FileNameInfo))
			{
				UE_LOGF(LogIoStore, Display, "  Surveying '%ls': %d shaders", *TargetFile.NormalizedSourcePath, SerializedShaders.ShaderEntries.Num());
				DematerializeSurveyArchive(Materializer, SerializedShaders, WorkerTables, NumWorkers);
			}
		});

		// Merge the worker tables
		FShaderRuntimeCanonicalTable* SurveyTable = Materializer->CreateCanonicalTable();
		Materializer->Merge(SurveyTable, WorkerTables);

		// Prune the merged table to the budget at hand
		FShaderRuntimeCanonicalTable* CanonicalTable = Materializer->CreateCanonicalTable();
		Materializer->Prune(CanonicalTable, SurveyTable);
		Materializer->Commit(CanonicalTable);
		
		// Cleanup
		Materializer->Discard(SurveyTable);
		for (FShaderRuntimeCanonicalTable* Table : WorkerTables)
		{
			Materializer->Discard(Table);
		}
		
		// Setup context
		FSharedMaterializationContext& Context = SharedCanonicalTables.Add(Platform);
		Context.Materializer = Materializer;
		Context.LocalCanonicalTable = CanonicalTable;
		
		// Try to load a frozen canonical table
		FString FrozenTablePath = FPaths::Combine(FPaths::ProjectDir(), TEXT("Build"), TEXT("ShaderMaterialization"),
			FString::Printf(TEXT("FrozenCanonicalTable-%s.bin"), *PlatformName.ToString()));
		
		if (IFileManager::Get().FileExists(*FrozenTablePath))
		{
			TUniquePtr<FArchive> FrozenAr(IFileManager::Get().CreateFileReader(*FrozenTablePath));
			if (FrozenAr)
			{
				FShaderRuntimeCanonicalTable* FrozenTable = Materializer->CreateCanonicalTable();
				Materializer->Serialize(FrozenTable, *FrozenAr);

				// A frozen table from another engine revision is discarded, the local table ships instead
				if (FrozenAr->IsError())
				{
					UE_LOGF(LogIoStore, Error, "Frozen canonical table '%ls' failed to deserialize, using the local table", *FrozenTablePath);
					Materializer->Discard(FrozenTable);
				}
				else
				{
					Materializer->BuildDematerializationTree(FrozenTable);
					Materializer->Commit(FrozenTable);

					Context.CanonicalTable = FrozenTable;
					Context.bUsingFrozenTable = true;

					UE_LOGF(LogIoStore, Display, "Loaded frozen canonical table from '%ls'", *FrozenTablePath);
				}
			}
		}

		if (!Context.bUsingFrozenTable)
		{
			Context.CanonicalTable = CanonicalTable;
			UE_LOGF(LogIoStore, Display, "No frozen canonical table found at '%ls', using local", *FrozenTablePath);
		}

		// Shape census against the shipping table, two strided sample passes, unless it already carries shapes
		if (IsShaderRuntimeClusteringEnabled() && !Materializer->HasShapeTable(Context.CanonicalTable))
		{
			int32 ArchiveCount = 0;
			TargetFileIterator.ForEachTargetFile([&](FContainerTargetFile& TargetFile)
			{
				FShaderLibraryNameInfo LibraryNameInfo;
				if (ParseIoStoreShaderLibraryName(LibraryNameInfo, *TargetFile.NormalizedSourcePath) && ShaderFormatToLegacyShaderPlatform(LibraryNameInfo.ShaderFormatName) == Platform && ShouldDematerializeArchive(LibraryNameInfo.ChunkName))
				{
					ArchiveCount++;
				}
			});

			UE_LOGF(LogIoStore, Display, "Shape census for platform %d: every shader of %d archives, %d workers", static_cast<int32>(Platform), ArchiveCount, NumWorkers);

			TArray<FShaderRuntimeCanonicalTable*> ShapeWorkers;
			ShapeWorkers.SetNum(NumWorkers);

			// One pass over every dematerialized archive into fresh worker tables
			auto SurveyPass = [&](const char* Name)
			{
				for (int32 i = 0; i < NumWorkers; i++)
				{
					ShapeWorkers[i] = Materializer->CreateCanonicalTable();
				}

				const double PassStart = FPlatformTime::Seconds();

				TargetFileIterator.ForEachTargetFile([&](FContainerTargetFile& TargetFile)
				{
					// Only the archives that are dematerialized feed the shape census
					FShaderLibraryNameInfo LibraryNameInfo;
					if (!ParseIoStoreShaderLibraryName(LibraryNameInfo, *TargetFile.NormalizedSourcePath) || ShaderFormatToLegacyShaderPlatform(LibraryNameInfo.ShaderFormatName) != Platform || !ShouldDematerializeArchive(LibraryNameInfo.ChunkName))
					{
						return;
					}

#if WITH_EDITORONLY_DATA
					if (TUniquePtr<FSerializedShaderArchiveBuffer> const* Assigned = AllAssignedSerializedShaders.Find(&TargetFile))
					{
						SurveyClusterShapesArchive(Materializer, Context.CanonicalTable, **Assigned, ShapeWorkers, NumWorkers);
						return;
					}
#endif

					FShaderLibraryNameInfo FileNameInfo;
					FSerializedShaderArchiveBuffer SerializedShaders;
					if (LoadSerializedShaders(TargetFile, SerializedShaders, false, &FileNameInfo))
					{
						SurveyClusterShapesArchive(Materializer, Context.CanonicalTable, SerializedShaders, ShapeWorkers, NumWorkers);
					}
				});

				UE_LOGF(LogIoStore, Display, "Shape census %s took %.1fs", Name, FPlatformTime::Seconds() - PassStart);
			};

			auto DiscardWorkers = [&]()
			{
				for (FShaderRuntimeCanonicalTable* Worker : ShapeWorkers)
				{
					Materializer->Discard(Worker);
				}
			};

			// Pass one counts the windows, Prune selects the shapes
			SurveyPass("Train Pass");
			FShaderRuntimeCanonicalTable* CensusTable = Materializer->CreateCanonicalTable();
			Materializer->Merge(CensusTable, ShapeWorkers);
			Materializer->Prune(Context.CanonicalTable, CensusTable);
			Materializer->Discard(CensusTable);
			DiscardWorkers();

			// Pass two tiles with the selected shapes and learns the predictors, Commit seals the section
			SurveyPass("Predictor Pass");
			Materializer->Merge(Context.CanonicalTable, ShapeWorkers);
			Materializer->Commit(Context.CanonicalTable);
			DiscardWorkers();
		}

		// Serialize the shipping table (frozen or local)
		TArray<uint8> TableData;
		FMemoryWriter TableAr(TableData);
		Materializer->Serialize(Context.CanonicalTable, TableAr);

		// Create io-chunk, save it as MaterializationCanonical-[SP]
		Context.TableChunk.ChunkId = ShaderCodeArchive::GetCanonicalTableChunkId(PlatformName);
		Context.TableChunk.CodeIoBuffer = FIoBuffer(FIoBuffer::Clone, TableData.GetData(), TableData.Num());
		Context.TableChunk.LoadOrderFactor = 0;

		// Diagnostic
		UE_LOGF(
			LogIoStore, Display, 
			"Canonical table for platform %d packaged as IoChunk '%ls' (%ls, %d bytes)",
			static_cast<int32>(Platform), *LexToString(Context.TableChunk.ChunkId), *PlatformName.ToString(), TableData.Num()
		);

		// Upload canonical table as build artifact if enabled
		if (CVarShaderLibraryUploadCanonicalTableArtifacts.GetValueOnAnyThread())
		{
			const FString BaseOutputPath = GIsBuildMachine ? GetBuildMachineArtifactBasePath() : FPaths::ProjectSavedDir();
			
			FString ArtifactPath = FPaths::Combine(BaseOutputPath, TEXT("ShaderMaterialization"), FString::Printf(TEXT("FrozenCanonicalTable-%s.bin"), *PlatformName.ToString()));
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(ArtifactPath), true);
			
			TUniquePtr<FArchive> ArtifactAr(IFileManager::Get().CreateFileWriter(*ArtifactPath));
			if (ArtifactAr)
			{
				ArtifactAr->Serialize(TableData.GetData(), TableData.Num());
				UE_LOGF(LogIoStore, Display, "Canonical table artifact written to '%ls'", *ArtifactPath);
			}
		}
	}
}

void FIoStoreShaderLibraryProcessor::ProcessShaderLibraries(const FIoStoreArguments& Arguments, TConstArrayView<TUniquePtr<FContainerTargetSpec>> ContainerTargets, FIoStoreShaderLibraryOutput& Output, IIoStoreWriter* GlobalIoStoreWriter)
{
	IOSTORE_CPU_SCOPE(ProcessShaderLibraries);

	const double LibraryStart = FPlatformTime::Seconds();
	TArray<FString> FormatAndPlatformNames;
	FString ProjectName;
	FString ProjectDir;

	// Cache input arguments
	PackageStore = Arguments.PackageStore.Get();
	ShaderOodleCompressor = Arguments.ShaderOodleCompressor;
	ShaderOodleLevel = Arguments.ShaderOodleLevel;

	// Resolve the packaged project name and directory from the .uproject path on the command line.
	// FApp::GetProjectName() returns "UnrealPak" in this context, so we must derive it from the command line.
	GetPackagedProjectNameAndTargetFormats(ContainerTargets, ProjectName, ProjectDir, FormatAndPlatformNames);

	FContainerTargetFileIterator TargetFileIterator;

	if (IsChunkOverrideEnabled(ProjectDir))
	{
#if WITH_EDITORONLY_DATA
		UE_LOGF(LogIoStore, Display, "Shader library chunk override is enabled");

		// Resolve [ShaderCodeLibrary.PakChunkOverride] +FormatTargetContainer entries before proxy generation, so the
		// subsequent proxy/drop/assign passes can consult FormatToOverrideContainer. Pass the cook's format list so
		// the resolver can drop rules whose format isn't produced (catches typos and cross-platform misconfiguration).
		ResolveFormatTargetContainerOverrides(ContainerTargets, FormatAndPlatformNames);

		// Mark containers for exclusion and route their packages to the destination so the override pipeline's
		// remaining passes skip them. Runs after ResolveFormatTargetContainerOverrides so format-target overrides win.
		BuildShaderAssignmentRedirects(ContainerTargets);

		//@lh-todo:
		//  We need to generate all target files for ShaderCodeLibrary chunks. The shader library headers for both IAD and non-IAD
		//  must be put into non-IAD containers, so they are always mounted and immediately installed.
		//  We shouldn't put those headers into the IAD containers just to move them back out into non-IAD containers.
		//  Clean up this code so that ProcessShaderLibraryFromTargetFile() can emplace shader library headers
		//  and shader code entries into separate containers; Also see 'MoveShaderLibraryTOCsToInstalledContainers' below.
		// Proxy shader library targets
		{
			IOSTORE_CPU_SCOPE(ProxyShaderLibraryTargets);

			if (!ProjectName.IsEmpty() && !FormatAndPlatformNames.IsEmpty())
			{
				// Add proxy target files for all containers that don't contain a shader library yet.
				// This provides the shader library targets for pakchunks that were overridden but didn't have an assigned shader library previously.
				//
				// When a format is listed in [ShaderCodeLibrary.PakChunkOverride] +FormatTargetContainer, only its override
				// container gets a proxy. All other containers are skipped for that format because their shaders will be
				// redirected into the override container during AssignShaderArchives, and any pre-existing source target
				// files for that format in other containers will be dropped post-preload.
				for (const FString& FormatAndPlatformName : FormatAndPlatformNames)
				{
					if (FContainerTargetSpec* const* OverrideTarget = FormatToOverrideContainer.Find(FormatAndPlatformName))
					{
						FContainerTargetSpec* OverrideContainer = *OverrideTarget;
						// The override container can legitimately contain other shader libraries that don't satisfy the
						// "this container has its canonical library" question.
						// Those foreign sources get dropped by the drop pass below; here we only care whether the canonical
						// proxy already exists. If it doesn't, add it -- the proxy is what AssignShaderArchives runs against
						// to produce the consolidated override library.
						bool bHasCanonicalProxy = false;
						for (const FContainerTargetFile& ExistingTargetFile : OverrideContainer->TargetFiles)
						{
							if (ExistingTargetFile.ChunkType == EContainerChunkType::ShaderCodeLibrary &&
								DoesTargetFileMatchCanonicalProxyName(ExistingTargetFile, *OverrideContainer, *ProjectName, FormatAndPlatformName))
							{
								bHasCanonicalProxy = true;
								break;
							}
						}
						if (!bHasCanonicalProxy)
						{
							FContainerTargetFile* ProxyTargetFile = AddShaderLibraryHeaderToContainerTarget(OverrideContainer, OverrideContainer->Name.ToString(), *ProjectName, *FormatAndPlatformName);
							UE_LOGF(LogIoStore, Display, "Add shader library proxy target file '%ls' to override container '%ls' (format '%ls')",
								*ProxyTargetFile->NormalizedSourcePath, *OverrideContainer->Name.ToString(), *FormatAndPlatformName);
						}
					}
					else
					{
						for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : ContainerTargets)
						{
							// Redirected containers don't get a proxy; the destination's proxy/source picks up their shaders.
							if (ContainersRedirectedFromAssignment.Contains(ContainerTarget.Get()))
							{
								continue;
							}

							// prevent duplicate shader library created in ondemand containers.
							if (EnumHasAnyFlags(ContainerTarget->ContainerFlags, EIoContainerFlags::OnDemand))
							{
								UE_LOGF(LogIoStore, Display, "Skipping shader library proxy for ondemand twin container '%ls' (shaders stay in its installed base container)", *ContainerTarget->Name.ToString());
								continue;
							}
							if (!HasContainerShaderLibraryFormat(*ContainerTarget, FormatAndPlatformName))
							{
								// Add new proxy target file for shader library, since it doesn't have one in the current container target for this format.
								FContainerTargetFile* ProxyTargetFile = AddShaderLibraryHeaderToContainerTarget(ContainerTarget.Get(), ContainerTarget->Name.ToString(), *ProjectName, *FormatAndPlatformName);
								UE_LOGF(LogIoStore, Display, "Add shader library proxy target file '%ls' to container '%ls'", *ProxyTargetFile->NormalizedSourcePath, *ContainerTarget->Name.ToString());
							}
						}
					}
				}
			}
			else
			{
				// If no other container had any shader libraries we could obtain the shader formats from,
				// skip creating proxy targets as there is nothing to re-assign shaders to (e.g. when packaging a Server).
				UE_LOGF(LogIoStore, Display, "Skipped shader library proxy targets due to missing shader format information from other containers (%d total)", ContainerTargets.Num());
			}
		}

		// Cache all target files and sort them by chunk dependency to ensure we deduplicate redundant shadermaps as tight as possible. 
		{
			for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : ContainerTargets)
			{
				BuildContainerTargetChunkDependencies(ContainerTarget.Get());
			}

			TargetFileIterator.ResetCache(ContainerTargets, EContainerChunkType::ShaderCodeLibrary);
			TargetFileIterator.SortByChunkDependency(ContainerTargetToChunkDependencies);
		}

		// Preload all shader archives, so we can re-assign shaders to their targets from monolithic libraries
		{
			IOSTORE_CPU_SCOPE(PreloadShaderLibraries);
			TargetFileIterator.ForEachTargetFile([this, &Arguments, &Output](FContainerTargetFile& TargetFile) -> void {
				if (!IsTargetFileExcludedFromChunkReassignment(TargetFile) && !PreloadShaderArchive(TargetFile))
				{
					UE_LOGF(LogIoStore, Warning, "Failed preloading shader library '%ls'", *TargetFile.NormalizedSourcePath);
				}
			});
		}

		// Normalize monolithic shader library source target files to the per-pakchunk "_Chunk<N>" naming form.
		// When the cooker emits a single shared shader library per format (e.g. "ShaderArchive-<Project>-PCD3D_SM6-PCD3D_SM6")
		// instead of pre-chunked libraries, the source target file's name lacks the "_Chunk<N>" suffix that the runtime uses
		// to look up a shader library on pakchunk mount (see FNamedShaderLibrary::OnPakFileMounted). Rewrite the source path
		// here, after preload has finished reading from it, so that AssignShaderArchives and ConvertToIoStoreShaderLibrary
		// produce ChunkIds that match the runtime's expected name pattern for the container the library lives in.
		{
			IOSTORE_CPU_SCOPE(NormalizeMonolithicShaderLibraryNames);
			static constexpr FStringView ChunkNameToken = TEXTVIEW("_Chunk");
			TargetFileIterator.ForEachTargetFile([this, &ProjectName](FContainerTargetFile& TargetFile) -> void {
				if (IsTargetFileExcludedFromChunkReassignment(TargetFile))
				{
					return;
				}
				FShaderLibraryNameInfo LibraryNameInfo;
				if (!LibraryNameInfo.ParseFromFilename(*TargetFile.NormalizedSourcePath))
				{
					return;
				}
				// Detect the "_Chunk<N>" suffix produced by AddShaderLibraryHeaderToContainerTarget. If absent, the file is
				// a monolithic source library that needs to be remapped onto its container's pakchunk identity.
				const int32 ChunkSuffixPos = LibraryNameInfo.ChunkName.Find(ChunkNameToken, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
				const int32 DigitPosAfterChunkToken = ChunkSuffixPos + ChunkNameToken.Len();
				const bool bAlreadyChunked = ChunkSuffixPos != INDEX_NONE
					&& DigitPosAfterChunkToken < LibraryNameInfo.ChunkName.Len()
					&& FChar::IsDigit(LibraryNameInfo.ChunkName[DigitPosAfterChunkToken]);
				if (bAlreadyChunked)
				{
					return;
				}
				check(TargetFile.ContainerTarget);

				// If the container name doesn't parse as "pakchunk<N>" and the chunk assigner didn't supply a chunk ID, renaming would silently alias chunk 0. 
				// Keep the cook-emitted name instead; such a library can still be loaded by opening it explicitly by name
				{
					int32 ParsedChunkId = INDEX_NONE;
					FString ParsedChunkIdSuffix;
					const FString ContainerName = TargetFile.ContainerTarget->Name.ToString();
					if (!FShaderLibraryNameInfo::ParsePakChunkId(ContainerName, ParsedChunkId, ParsedChunkIdSuffix)
						&& GetContainerChunkId(*TargetFile.ContainerTarget) == INDEX_NONE)
					{
						UE_LOGF(LogIoStore, Display,
							"Skipping pakchunk normalization of monolithic shader library '%ls': container '%ls' does not parse as pakchunk<N> and has no assigner-supplied chunk ID. "
							"The library keeps its cooked name and will not be found via pakchunk mount lookup; open it explicitly by name if it must be loaded.",
							*TargetFile.NormalizedSourcePath, *ContainerName);
						return;
					}
				}

				const FString OldName = TargetFile.NormalizedSourcePath;
				TargetFile.NormalizedSourcePath = GetShaderChunkNameFromPakChunk(
					TargetFile.ContainerTarget->Name.ToString(),
					*ProjectName,
					*LibraryNameInfo.GetFormatAndPlatformName(),
					GetContainerChunkId(*TargetFile.ContainerTarget));
				TargetFile.ChunkId = FIoChunkId::InvalidChunkId;

				// Mirror the normalized base name into DestinationPath so the .utoc directory index reflects the same library name as the IoChunkId
				// This is mainly cosmetic as the library is loaded by IoChunkId
				if (!TargetFile.DestinationPath.IsEmpty())
				{
					const FString OldDestinationPath = TargetFile.DestinationPath;
					const FString DestDir = FPaths::GetPath(TargetFile.DestinationPath);
					const FString DestExt = FPaths::GetExtension(TargetFile.DestinationPath, /*bIncludeDot=*/true);
					TargetFile.DestinationPath = DestDir.IsEmpty()
						? TargetFile.NormalizedSourcePath + DestExt
						: DestDir / (TargetFile.NormalizedSourcePath + DestExt);

					UE_LOGF(LogIoStore, Display,
						"Renamed monolithic shader library DestinationPath '%ls' to '%ls' for container '%ls'",
						*OldDestinationPath, *TargetFile.DestinationPath, *TargetFile.ContainerTarget->Name.ToString());
				}

				UE_LOGF(LogIoStore, Display,
					"Normalized monolithic shader library source '%ls' to '%ls' for container '%ls'",
					*OldName, *TargetFile.NormalizedSourcePath, *TargetFile.ContainerTarget->Name.ToString());
			});
		}

		// Normalization can map several source libraries in one container onto the same name, e.g. the base game library and
		// each embedded plugin's library in pakchunk0 all become "<Project>_Chunk0". The shader library ChunkId is derived from
		// that name alone, so keep one target file per name. The dropped files' shaders were already pooled during preload and
		// the survivor is rebuilt from that pool in AssignShaderArchives.
		{
			IOSTORE_CPU_SCOPE(DropDuplicateNormalizedShaderLibraries);
			bool bDroppedAny = false;
			for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : ContainerTargets)
			{
				TSet<FString> SeenLibraryNames;
				for (auto Iter = ContainerTarget->TargetFiles.CreateIterator(); Iter; ++Iter)
				{
					if (Iter->ChunkType != EContainerChunkType::ShaderCodeLibrary)
					{
						continue;
					}
					if (IsTargetFileExcludedFromChunkReassignment(*Iter))
					{
						continue;
					}
					bool bAlreadySeen = false;
					SeenLibraryNames.Add(FPaths::GetCleanFilename(Iter->NormalizedSourcePath), &bAlreadySeen);
					if (bAlreadySeen)
					{
						UE_LOGF(LogIoStore, Display,
							"Dropping duplicate shader library target '%ls' (destination '%ls') from container '%ls'; another target file already produces this library",
							*Iter->NormalizedSourcePath, *Iter->DestinationPath, *ContainerTarget->Name.ToString());
						Iter.RemoveCurrent();
						bDroppedAny = true;
					}
				}
			}

			// TArray::RemoveCurrent invalidates the iterator's cached FContainerTargetFile pointers.
			if (bDroppedAny)
			{
				TargetFileIterator.ResetCache(ContainerTargets, EContainerChunkType::ShaderCodeLibrary);
				TargetFileIterator.SortByChunkDependency(ContainerTargetToChunkDependencies);
			}
		}

		// Drop shader library source target files for overridden formats from any container that is NOT the override target.
		// Their shaders were already pooled into AllMonolithicShaderArchives during preload, and the override container
		// will receive every shader for that format in AssignShaderArchives. Leaving these files in place would produce
		// stale empty target files in the wrong containers, and the iterator would still try to convert them.
		if (FormatToOverrideContainer.Num() > 0)
		{
			IOSTORE_CPU_SCOPE(DropOverriddenFormatSourceFiles);
			bool bDroppedAny = false;
			for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : ContainerTargets)
			{
				for (auto Iter = ContainerTarget->TargetFiles.CreateIterator(); Iter; ++Iter)
				{
					if (Iter->ChunkType != EContainerChunkType::ShaderCodeLibrary)
					{
						continue;
					}
					if (IsTargetFileExcludedFromChunkReassignment(*Iter))
					{
						continue;
					}
					FShaderLibraryNameInfo LibraryNameInfo;
					if (!LibraryNameInfo.ParseFromFilename(*Iter->NormalizedSourcePath))
					{
						continue;
					}
					const FString FormatAndPlatformName = LibraryNameInfo.GetFormatAndPlatformName();
					if (FContainerTargetSpec* const* OverrideTarget = FormatToOverrideContainer.Find(FormatAndPlatformName))
					{
						const bool bIsInOverrideContainer = (*OverrideTarget == ContainerTarget.Get());
						// Drop unless this target file is the override container's canonical proxy.
						const bool bIsCanonicalProxy = bIsInOverrideContainer &&
							DoesTargetFileMatchCanonicalProxyName(*Iter, *ContainerTarget, *ProjectName, FormatAndPlatformName);
						if (!bIsCanonicalProxy)
						{
							UE_LOGF(LogIoStore, Display,
								"Dropping shader library target '%ls' from container '%ls'; format '%ls' is overridden to container '%ls'",
								*Iter->NormalizedSourcePath, *ContainerTarget->Name.ToString(), *FormatAndPlatformName, *(*OverrideTarget)->Name.ToString());
							Iter.RemoveCurrent();
							bDroppedAny = true;
						}
					}
				}
			}

			// TArray::RemoveCurrent invalidates the iterator's cached FContainerTargetFile pointers.
			// Rebuild the iterator before the assign pass uses it again.
			if (bDroppedAny)
			{
				TargetFileIterator.ResetCache(ContainerTargets, EContainerChunkType::ShaderCodeLibrary);
				TargetFileIterator.SortByChunkDependency(ContainerTargetToChunkDependencies);
			}
		}

		// Split IAD pairs: the base takes the shadermaps its resident children share with the IAD container.
		BuildIADSplitPromotions(ContainerTargets);
		if (!IADSplitPromotions.IsEmpty())
		{
			// The IAD containers now depend on their bases, so re-sort to assign each base first.
			TargetFileIterator.SortByChunkDependency(ContainerTargetToChunkDependencies);
		}

		// Now assign shader archives to their final target files
		{
			IOSTORE_CPU_SCOPE(AssignShaderArchives);
			TargetFileIterator.ForEachTargetFile([this, &Arguments, &Output](FContainerTargetFile& TargetFile) -> void {
				if (!IsTargetFileExcludedFromChunkReassignment(TargetFile) && !AssignShaderArchives(TargetFile))
				{
					UE_LOGF(LogIoStore, Warning, "Failed assigning shader archives for target library '%ls'", *TargetFile.NormalizedSourcePath);
				}
			});
		}

		// Report what the redirect cost each destination (no-op when no redirects fired).
		LogShaderRedirectStats();
#else
		UE_LOGF(LogIoStore, Warning, "Shader library chunk override is enabled, but not supported (WITH_EDITORONLY_DATA=0)");
#endif // WITH_EDITORONLY_DATA
	}
	else
	{
		UE_LOGF(LogIoStore, Display, "Shader library chunk override is disabled");

		TargetFileIterator.ResetCache(ContainerTargets, EContainerChunkType::ShaderCodeLibrary);
	}

	// Build all canonical tables
	BuildSharedMaterializationCanonicalTables(TargetFileIterator, Arguments.CookedDir, FPaths::GetPath(Arguments.GlobalContainerPath));

	{
		IOSTORE_CPU_SCOPE(ConvertShaderLibraries);
		TargetFileIterator.ForEachTargetFile([this, &Arguments, &Output, &ProjectDir](FContainerTargetFile& TargetFile) -> void {
			if (!ProcessShaderLibraryFromTargetFile(Arguments, TargetFile, Output, ProjectDir))
			{
				UE_LOGF(LogIoStore, Warning, "Failed converting shader library '%ls'", *TargetFile.NormalizedSourcePath);
			}
		});
	}

	// Fallback twins are appended to their containers only now, the iterator above holds pointers into the target file arrays
	for (FContainerTargetFile& FallbackTargetFile : PendingFallbackTargetFiles)
	{
		FContainerTargetSpec* FallbackContainerTarget = FallbackTargetFile.ContainerTarget;
		FallbackContainerTarget->TargetFiles.Add(MoveTemp(FallbackTargetFile));
	}
	PendingFallbackTargetFiles.Empty();

	// Append canonical table chunks directly to global.utoc and discard tables
	for (auto& [Platform, Ctx] : SharedCanonicalTables)
	{
		if (GlobalIoStoreWriter && Ctx.TableChunk.CodeIoBuffer.DataSize() > 0)
		{
			FIoWriteOptions WriteOptions;
			WriteOptions.DebugName = TEXT("MaterializationCanonicalTable");
			GlobalIoStoreWriter->Append(Ctx.TableChunk.ChunkId, MoveTemp(Ctx.TableChunk.CodeIoBuffer), WriteOptions);
			UE_LOGF(LogIoStore, Display, "Appended canonical table IoChunk '%ls' to global container", *LexToString(Ctx.TableChunk.ChunkId));
		}

		// Discard local table (if separate from shipping table)
		if (Ctx.LocalCanonicalTable && Ctx.LocalCanonicalTable != Ctx.CanonicalTable)
		{
			Ctx.Materializer->Discard(Ctx.LocalCanonicalTable);
			Ctx.LocalCanonicalTable = nullptr;
		}
		// Discard shipping table (frozen or local)
		if (Ctx.CanonicalTable)
		{
			Ctx.Materializer->Discard(Ctx.CanonicalTable);
			Ctx.CanonicalTable = nullptr;
		}
	}

	{
		IOSTORE_CPU_SCOPE(UpdatePackageStoreShaders);
		for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : ContainerTargets)
		{
			for (FCookedPackage* Package : ContainerTarget->Packages)
			{
				UpdatePackageStoreShaders(Package, ContainerTarget->Name);
			}
		}
	}

	// Transfer ownership of shader information (all previously allocated FShaderInfo entries) to the container targets
	{
		IOSTORE_CPU_SCOPE(AddShaderCodeToContainer);
		for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : ContainerTargets)
		{
			AddAllReferencedShadersToContainerTarget(ContainerTarget.Get(), Output);
		}
	}

	// Finally, move all shader library header chunks from OnDemand containers back into their equivalent standard containers.
	// This ensures the header (or table-of-content rather) is installed before any shaders are loaded on-demand.
	// The alternative would be to install the header from the OnDemand container as soon as its mounted,
	// but that eliminates the purpose of OnDemand data and would unnecessarily increase download sizes.
	if (IsChunkOverrideEnabled(ProjectDir))
	{
		IOSTORE_CPU_SCOPE(MoveShaderLibraryTOCsToInstalledContainers);

		FContainerTargetSpec* PrimaryContainerForOnDemandShaderLibTOC = FindPrimaryContainerForOnDemandShaderLibTOC(ContainerTargets);

		for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : ContainerTargets)
		{
			if (const int32 ChunkId = GetConditionalChunkId(*ContainerTarget, true); ChunkId != INDEX_NONE)
			{
				for (auto Iter = ContainerTarget->TargetFiles.CreateIterator(); Iter; ++Iter)
				{
					if (Iter->ChunkType == EContainerChunkType::ShaderCodeLibrary)
					{
						// We found a shader code library chunk in an OnDemand container.
						if (FContainerTargetSpec* NewContainerTarget = FindNonOnDemandContainerTarget(ContainerTargets, PrimaryContainerForOnDemandShaderLibTOC, ChunkId))
						{
							// Move the target file into the regular container.
							UE_LOGF(LogIoStore, Display, "Moved ShaderCodeLibrary header '%ls' (ChunkId='%ls') out of OnDemand container '%ls' into regular container '%ls'",
								*Iter->NormalizedSourcePath, *LexToString(Iter->ChunkId), *ContainerTarget->Name.ToString(), *NewContainerTarget->Name.ToString());
							NewContainerTarget->TargetFiles.Add(MoveTemp(*Iter));
							Iter.RemoveCurrent();
						}
						else
						{
							UE_LOGF(LogIoStore, Error, "Failed to move ShaderCodeLibrary header '%ls' (ChunkId='%ls') out of OnDemand container '%ls'",
								*Iter->NormalizedSourcePath, *LexToString(Iter->ChunkId), *ContainerTarget->Name.ToString());
						}
					}
				}
			}
		}
	}

#if WITH_EDITORONLY_DATA
	// Dump shader chunk re-assignment to text file if debug information is enabled
	if (IsChunkOverrideEnabled(ProjectDir) && IsChunkOverrideDebugEnabled())
	{
		for (const FString& FormatAndPlatformName : FormatAndPlatformNames)
		{
			LogChunkOverrideStats(FName(FormatAndPlatformName));

			const FString DebugLibFolder = FSerializedShaderArchive::MakeDebugDirectory();
			IFileManager::Get().MakeDirectory(*DebugLibFolder, true);
			const FString DebugFilename = DebugLibFolder / FString::Printf(TEXT("ShaderChunkOverride-%s.txt"), *FormatAndPlatformName);
			if (TUniquePtr<FArchive> DebugFileWriter = TUniquePtr<FArchive>(IFileManager::Get().CreateFileWriter(*DebugFilename)))
			{
				if (!DumpChunkOverrideDebugInfo(FName(FormatAndPlatformName), *DebugFileWriter))
				{
					UE_LOGF(LogIoStore, Warning, "Failed to save debug output: '%ls'", *DebugFilename);
				}
			}
		}
	}
#endif

	const double LibraryEnd = FPlatformTime::Seconds();
	UE_LOGF(LogIoStore, Display, "Shaders processed in %.2f seconds", LibraryEnd - LibraryStart);
}

bool FIoStoreShaderLibraryProcessor::ProcessShaderLibraryFromTargetFile(const FIoStoreArguments& Arguments, FContainerTargetFile& TargetFile, FIoStoreShaderLibraryOutput& Output, const FString& ProjectDir)
{
	IOSTORE_CPU_SCOPE(ConvertShaderLibrary);

	FContainerTargetSpec* ContainerTarget = TargetFile.ContainerTarget;
	checkf(ContainerTarget, TEXT("Target file for shader library '%s' is missing its parent node (ContainerTarget is null)"), *TargetFile.NormalizedSourcePath);

	FSerializedShaderArchiveBuffer LoadedSerializedShaders;
	const FSerializedShaderArchiveBuffer* FallbackSerializedShaders = nullptr;

	if (IsChunkOverrideEnabled(ProjectDir) && !IsTargetFileExcludedFromChunkReassignment(TargetFile))
	{
#if WITH_EDITORONLY_DATA
		// Find shader archive that was assigned to the current target file and convert it into an IoStore shader library
		if (TUniquePtr<FSerializedShaderArchiveBuffer> const* SerializedShaders = AllAssignedSerializedShaders.Find(&TargetFile))
		{
			if (!ConvertToIoStoreShaderLibrary(TargetFile, **SerializedShaders, ProjectDir, nullptr))
			{
				return false;
			}

			FShaderLibraryNameInfo LibraryNameInfo;
			if (ParseIoStoreShaderLibraryName(LibraryNameInfo, *TargetFile.NormalizedSourcePath) && WantsFallbackArchive(LibraryNameInfo))
			{
				FallbackSerializedShaders = SerializedShaders->Get();
			}
		}
		else
		{
			return true; // Ok, no shader library assigned to this targe file
		}
#else
		ensureMsgf(false, TEXT("Cannot re-assign shader archives, because WITH_EDITORONLY_DATA=0"));
		return false;
#endif // WITH_EDITORONLY_DATA
	}
	else
	{
		// Without chunk override, convert shader library directly from archive chunk to pakchunk
		FShaderLibraryNameInfo LibraryNameInfo;
		if (!LoadSerializedShaders(TargetFile, LoadedSerializedShaders, false, &LibraryNameInfo))
		{
			return false;
		}
		ShaderMapAssetAssociations.Append(LoadedSerializedShaders.GetShaderMapAssetAssociations());

		// Keep track of old and new pakchunks if debug information is enabled (also for non-chunked targets)
		if (IsChunkOverrideDebugEnabled())
		{
			AddShaderMapsToPakChunkDebugInfo(TargetFile, LoadedSerializedShaders, FName(LibraryNameInfo.GetFormatAndPlatformName()), ChunkAssignment_Old | ChunkAssignment_New);
		}

		if (!ConvertToIoStoreShaderLibrary(TargetFile, LoadedSerializedShaders, ProjectDir, nullptr))
		{
			return false;
		}

		if (WantsFallbackArchive(LibraryNameInfo))
		{
			FallbackSerializedShaders = &LoadedSerializedShaders;
		}
	}

	const bool bIsGlobalShaderLibrary = IsTargetFileGlobalShaderLibrary(TargetFile);
	const FShaderInfo::EShaderType ShaderType = bIsGlobalShaderLibrary ? FShaderInfo::Global : FShaderInfo::Normal;
	FlushCodeIoChunks(ContainerTarget, Output, ShaderType, true);

	// The twin reuses the conversion scratch, so it follows the flush
	if (FallbackSerializedShaders)
	{
		ConvertFallbackShaderLibrary(ContainerTarget, TargetFile.NormalizedSourcePath, *FallbackSerializedShaders, Output, ProjectDir);
	}

	return true;
}

bool FIoStoreShaderLibraryProcessor::WantsFallbackArchive(const FShaderLibraryNameInfo& LibraryNameInfo) const
{
	if (!GetShaderLibraryFallbackConfig().Selects(LibraryNameInfo.ChunkName))
	{
		return false;
	}

	// A twin of a library that keeps its original form is just a duplicate
	if (!ShouldDematerializeArchive(LibraryNameInfo.ChunkName))
	{
		if (GetShaderLibraryFallbackConfig().Mode == EShaderLibrarySelection::Select)
		{
			UE_LOGF(LogIoStore, Warning, "Shader library '%ls' is selected for a fallback twin but is not dematerialized, no twin is shipped", *LibraryNameInfo.GetLibraryName());
		}
		return false;
	}
	return SharedCanonicalTables.Contains(ShaderFormatToLegacyShaderPlatform(LibraryNameInfo.ShaderFormatName));
}

void FIoStoreShaderLibraryProcessor::ConvertFallbackShaderLibrary(FContainerTargetSpec* ContainerTarget, const FString& SourcePath, const FSerializedShaderArchiveBuffer& SerializedShaders, FIoStoreShaderLibraryOutput& Output, const FString& ProjectDir)
{
	FShaderLibraryNameInfo LibraryNameInfo;
	if (!ParseIoStoreShaderLibraryName(LibraryNameInfo, *SourcePath))
	{
		return;
	}

	// The runtime opens the twin by this name next to the dematerialized library
	const FString FallbackFilename = FString::Printf(TEXT("ShaderArchive-%s-%s.ushaderbytecode"), *ShaderCodeArchive::GetFallbackLibraryName(LibraryNameInfo.ChunkName), *LibraryNameInfo.GetFormatAndPlatformName());
	FContainerTargetFile FallbackTargetFile;
	FallbackTargetFile.ContainerTarget = ContainerTarget;
	FallbackTargetFile.NormalizedSourcePath = FPaths::GetPath(SourcePath) / FallbackFilename;
	FallbackTargetFile.ChunkType = EContainerChunkType::ShaderCodeLibrary;
	FallbackTargetFile.ChunkId = FIoChunkId::InvalidChunkId;

	UE_LOGF(LogIoStore, Display, "Converting fallback shader library '%ls' for '%ls'", *FallbackTargetFile.NormalizedSourcePath, *LibraryNameInfo.GetLibraryName());
	if (!ConvertToIoStoreShaderLibrary(FallbackTargetFile, SerializedShaders, ProjectDir, &LibraryNameInfo.ChunkName))
	{
		UE_LOGF(LogIoStore, Warning, "Failed converting fallback shader library '%ls'", *FallbackTargetFile.NormalizedSourcePath);
		return;
	}

	// Global when the library it shadows is, and kept off the shadermaps so packages only link the primary copy
	const FShaderInfo::EShaderType ShaderType = IsGlobalShaderLibraryPath(SourcePath) ? FShaderInfo::Global : FShaderInfo::Normal;
	FlushCodeIoChunks(ContainerTarget, Output, ShaderType, false);

	PendingFallbackTargetFiles.Add(MoveTemp(FallbackTargetFile));
}

#if WITH_EDITORONLY_DATA

// Print the set of chunk dependency IDs to string for logging, e.g. "None", "0", "0, 1" etc.
static FString PrintChunkDependenciesToString(const TSet<int32>& InChunkDependencies)
{
	TStringBuilder<1024> OutString;
	if (InChunkDependencies.IsEmpty())
	{
		OutString.Append(TEXT("None"));
	}
	else
	{
		for (int32 ChunkId : InChunkDependencies)
		{
			if (OutString.Len() > 0)
			{
				OutString.Append(TEXT(", "));
			}
			OutString.Appendf(TEXT("%d"), ChunkId);
		}
	}
	return FString(OutString);
}

// Reads +FormatTargetContainer entries from [ShaderCodeLibrary.PakChunkOverride] in GEngineIni and resolves each one
// against the active container target list. Populates FormatToOverrideContainer for use by subsequent passes.
//
// Accepted ini schema:
//   [ShaderCodeLibrary.PakChunkOverride]
//   +FormatTargetContainer=(Format="PCD3D_SM5-PCD3D_SM5",Container="pakchunk0")
//   ...
//
// Format must match the full <ShaderFormat>-<ShaderPlatform> string parsed from a *.ushaderbytecode filename.
// Container is matched by boundary-aware comparison against FContainerTargetSpec::Name (see DoesContainerNameMatchSpec):
// the configured value must equal the container name exactly OR be the same name minus its '-<Platform>' suffix.
// So "pakchunk0" resolves to "pakchunk0-WindowsClient" or "pakchunk0-Windows", but NOT to "pakchunk00" or
// "pakchunk0optional". To target a suffix-bearing container, write its name in full (e.g. "pakchunk0optional").
void FIoStoreShaderLibraryProcessor::ResolveFormatTargetContainerOverrides(TConstArrayView<TUniquePtr<FContainerTargetSpec>> ContainerTargets, TArrayView<const FString> InFormatAndPlatformNames)
{
	FormatToOverrideContainer.Empty();
	AllPackagesAcrossContainers.Empty();

	TArray<FString> ConfigEntries;
	GConfig->GetArray(TEXT("ShaderCodeLibrary.PakChunkOverride"), TEXT("FormatTargetContainer"), ConfigEntries, GEngineIni);

	for (const FString& Entry : ConfigEntries)
	{
		FString Format;
		FString Container;
		const TCHAR* Stream = *Entry;
		if (!FParse::Value(Stream, TEXT("Format="), Format) || !FParse::Value(Stream, TEXT("Container="), Container))
		{
			UE_LOGF(LogIoStore, Display,
				"Malformed [ShaderCodeLibrary.PakChunkOverride] +FormatTargetContainer entry '%ls' ignored. Expected '(Format=\"...\",Container=\"...\")'.",
				*Entry);
			continue;
		}

		// Validate the configured format actually appears in this cook. Catches typos and stray cross-platform config
		// (e.g. a PCD3D_SM5 rule running on a Console cook). Skipped if the cook produced no formats at all -- that case
		// is already reported elsewhere as "Skipped shader library proxy targets due to missing shader format information".
		if (InFormatAndPlatformNames.Num() > 0 && !InFormatAndPlatformNames.Contains(Format))
		{
			UE_LOGF(LogIoStore, Log,
				"FormatTargetContainer override for format '%ls' has no matching shader library in this cook; ignoring rule. "
				"Check spelling, or scope this config to platforms that produce the format.",
				*Format);
			continue;
		}

		// Resolve container by boundary-aware match against ContainerTarget->Name. The configured value must equal the
		// container name exactly, or be the same name minus its '-<Platform>' suffix. So "pakchunk32" matches
		// "pakchunk32-WindowsClient" but NOT "pakchunk320" or "pakchunk32optional". Plain substring matching would
		// silently mis-route shaders to a similarly-prefixed container.
		FContainerTargetSpec* ResolvedContainer = nullptr;
		for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : ContainerTargets)
		{
			if (DoesContainerNameMatchSpec(ContainerTarget->Name.ToString(), Container))
			{
				ResolvedContainer = ContainerTarget.Get();
				break;
			}
		}
		if (!ResolvedContainer)
		{
			UE_LOGF(LogIoStore, Log,
				"FormatTargetContainer override for format '%ls' references container '%ls' which does not exist; ignoring rule.",
				*Format, *Container);
			continue;
		}

		// If the resolved target is an on-demand/IAD container, the existing TOC-move pass will still relocate the
		// shader library header out of it. Inform the user so the configuration's effect is unsurprising.
		if (IsOnDemandContainer(*ResolvedContainer))
		{
			UE_LOGF(LogIoStore, Display,
				"FormatTargetContainer override for format '%ls' targets IAD container '%ls'; "
				"shader code will land in this container, but the shader library TOC will still relocate per OnDemand rules.",
				*Format, *ResolvedContainer->Name.ToString());
		}

		if (FContainerTargetSpec** ExistingEntry = FormatToOverrideContainer.Find(Format))
		{
			UE_LOGF(LogIoStore, Error,
				"FormatTargetContainer override for format '%ls' is specified more than once; keeping the first mapping ('%ls') and ignoring the duplicate ('%ls').",
				*Format, *(*ExistingEntry)->Name.ToString(), *ResolvedContainer->Name.ToString());
			continue;
		}

		UE_LOGF(LogIoStore, Display,
			"FormatTargetContainer override active: format '%ls' -> container '%ls'",
			*Format, *ResolvedContainer->Name.ToString());
		FormatToOverrideContainer.Add(Format, ResolvedContainer);
	}

	// Populate AllPackagesAcrossContainers iff at least one override resolved. The override-target assignment path uses
	// this set as a permissive package filter for FEditorShaderCodeArchive::CreateNamedChunk -- effectively "include
	// every shadermap referenced by any package," which is the intended semantics for a format-redirect override.
	if (FormatToOverrideContainer.Num() > 0)
	{
		for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : ContainerTargets)
		{
			for (const FCookedPackage* CookedPackage : ContainerTarget->Packages)
			{
				AllPackagesAcrossContainers.Add(CookedPackage->PackageName);
			}
		}
	}
}

bool FIoStoreShaderLibraryProcessor::IsTargetFileExcludedFromChunkReassignment(const FContainerTargetFile& TargetFile) const
{
	if (IsTargetFileGlobalShaderLibrary(TargetFile))
	{
		return true;
	}
#if WITH_EDITORONLY_DATA
	// Redirected containers take the non-override path; the destination picks up their shaders via
	// AdditionalAssignmentPackages.
	if (TargetFile.ContainerTarget != nullptr
		&& ContainersRedirectedFromAssignment.Contains(TargetFile.ContainerTarget))
	{
		return true;
	}
#endif
	return false;
}

void FIoStoreShaderLibraryProcessor::BuildShaderAssignmentRedirects(TConstArrayView<TUniquePtr<FContainerTargetSpec>> ContainerTargets)
{
	ContainersRedirectedFromAssignment.Empty();
	AdditionalAssignmentPackages.Empty();

	const bool bRedirectIAD = !IsIADShaderAssignmentAllowed();

	// IAD redirect honors PrimaryContainerForIADShaderCodeRedirect (opt-in, with chunk0 fallback).
	// Named-pakchunk safety net always goes to chunk0 (kicks in when pak can't resolve the container's chunk ID).
	FContainerTargetSpec* IADDestination = bRedirectIAD ? FindIADShaderRedirectDestination(ContainerTargets) : nullptr;
	FContainerTargetSpec* NamedDestination = FindAlwaysInstalledContainer(ContainerTargets);

	bool bAnyIADRedirectHint = false;
	if (bRedirectIAD)
	{
		for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : ContainerTargets)
		{
			if (IsIADContainer(*ContainerTarget) && !ContainerTarget->IADShaderRedirectContainer.IsEmpty())
			{
				bAnyIADRedirectHint = true;
				break;
			}
		}
	}

	if (!IADDestination && !NamedDestination && !bAnyIADRedirectHint)
	{
		// Without any destination, redirected containers fall through to normal override processing so no shadermaps are lost.
		UE_LOGF(LogIoStore, Display,
			"Shader assignment redirect skipped: no destination container available (configure [ShaderCodeLibrary.PakChunkOverride]:PrimaryContainerForIADShaderCodeRedirect or ensure a chunk0 container exists).");
		return;
	}

	// Containers that are values of FormatToOverrideContainer are explicit format-target destinations and
	// must keep their shader assignment regardless of IAD/named status -- ini-driven overrides win.
	TSet<const FContainerTargetSpec*> FormatTargetContainers;
	for (const TPair<FString, FContainerTargetSpec*>& Pair : FormatToOverrideContainer)
	{
		FormatTargetContainers.Add(Pair.Value);
	}

	for (const TUniquePtr<FContainerTargetSpec>& ContainerTarget : ContainerTargets)
	{
		const bool bIsIADRedirect = bRedirectIAD && IsIADContainer(*ContainerTarget);

		// Redirect non-numeric containers that lack a cook-emitted shader library. When a cook source is present,
		// the existing override pipeline handles naming via the bAlreadyChunked normalize skip.
		const bool bIsNamedRedirect = IsNonNumericPakChunkContainer(*ContainerTarget)
			&& GetContainerChunkId(*ContainerTarget) == INDEX_NONE
			&& !HasAnyShaderLibraryTargetFile(*ContainerTarget);

		if (!bIsIADRedirect && !bIsNamedRedirect)
		{
			// No redirect reason applies to this container, go to the next one
			continue;
		}

		if (FormatTargetContainers.Contains(ContainerTarget.Get()))
		{
			UE_LOGF(LogIoStore, Display,
				"Shader assignment redirect skipped for container '%ls': container is an explicit FormatTargetContainer override.",
				*ContainerTarget->Name.ToString());
			continue;
		}

		FContainerTargetSpec* Destination = bIsIADRedirect
			? FindIADShaderRedirectDestinationForContainer(ContainerTargets, *ContainerTarget, IADDestination)
			: NamedDestination;
		if (!Destination)
		{
			UE_LOGF(LogIoStore, Display,
				"Shader assignment redirect skipped for container '%ls': no destination resolved for reason '%ls'.",
				*ContainerTarget->Name.ToString(), bIsIADRedirect ? TEXT("IAD") : TEXT("non-numeric pakchunk name"));
			continue;
		}

		ContainersRedirectedFromAssignment.Add(ContainerTarget.Get());
		TSet<FName>& RedirectedPackages = AdditionalAssignmentPackages.FindOrAdd(Destination);
		for (const FCookedPackage* CookedPackage : ContainerTarget->Packages)
		{
			RedirectedPackages.Add(CookedPackage->PackageName);
		}

		// Merge each cook-emitted shader library into the monolithic archive so the destination's assign pass can
		// pull its shadermaps out, then drop the TargetFiles so this container produces no shader output of its
		// own and the TOC-move pass has nothing to relocate.
		int32 MergedTargetFiles = 0;
		for (auto Iter = ContainerTarget->TargetFiles.CreateIterator(); Iter; ++Iter)
		{
			if (Iter->ChunkType == EContainerChunkType::ShaderCodeLibrary)
			{
				if (!PreloadShaderArchive(*Iter))
				{
					UE_LOGF(LogIoStore, Warning,
						"Failed preloading shader library '%ls' from redirected container '%ls'; its shadermaps will not reach the destination.",
						*Iter->NormalizedSourcePath, *ContainerTarget->Name.ToString());
				}
				Iter.RemoveCurrent();
				++MergedTargetFiles;
			}
		}

		const TCHAR* Reason = bIsIADRedirect ? TEXT("IAD") : TEXT("non-numeric pakchunk name");
		UE_LOGF(LogIoStore, Display,
			"Shader assignment redirected: '%ls' -> '%ls' (%d packages, %d shader library target files merged into destination, reason: %ls)",
			*ContainerTarget->Name.ToString(), *Destination->Name.ToString(),
			ContainerTarget->Packages.Num(), MergedTargetFiles, Reason);
	}
}

void FIoStoreShaderLibraryProcessor::BuildIADSplitPromotions(TConstArrayView<TUniquePtr<FContainerTargetSpec>> ContainerTargets)
{
	IADSplitPromotions.Empty();
	if (!IsIADShaderAssignmentAllowed())
	{
		return;
	}

	for (const TUniquePtr<FContainerTargetSpec>& IADContainer : ContainerTargets)
	{
		if (!IsIADContainer(*IADContainer) || IADContainer->IADShaderRedirectContainer.IsEmpty() || ContainersRedirectedFromAssignment.Contains(IADContainer.Get()))
		{
			continue;
		}

		FContainerTargetSpec* Base = FindIADShaderRedirectBase(ContainerTargets, *IADContainer);
		const FContainerChunkDependency* BaseDependency = Base ? ContainerTargetToChunkDependencies.Find(Base) : nullptr;
		FContainerChunkDependency* IADDependency = ContainerTargetToChunkDependencies.Find(IADContainer.Get());
		if (!BaseDependency || BaseDependency->ChunkId == INDEX_NONE || !IADDependency)
		{
			UE_LOGF(LogIoStore, Warning, "IAD split: no resident base '%ls' with a chunk id for '%ls'; all of its shadermaps stay on demand and children of the base cannot deduplicate against them.",
				*IADContainer->IADShaderRedirectContainer, *IADContainer->Name.ToString());
			continue;
		}

		FIADSplitPromotion& Promotion = IADSplitPromotions.FindOrAdd(Base);
		TSet<FShaderHash> IADShaderMaps;
		for (const FCookedPackage* CookedPackage : IADContainer->Packages)
		{
			Promotion.IADPackages.Add(CookedPackage->PackageName);
			if (const FShaderMapAssetAssociations::FAssociatedAssetData* AssetData = ShaderMapAssetAssociations.FindAsset(CookedPackage->PackageName))
			{
				IADShaderMaps.Append(AssetData->ShaderMaps);
			}
		}

		// A resident container that lists the base among its parents dedups against it, so anything it shares with the IAD container must live in the base
		TSet<FShaderHash> SharedShaderMaps;
		int32 NumChildren = 0;
		for (const TUniquePtr<FContainerTargetSpec>& Child : ContainerTargets)
		{
			const FContainerChunkDependency* ChildDependency = (Child.Get() != Base && Child.Get() != IADContainer.Get()) ? ContainerTargetToChunkDependencies.Find(Child.Get()) : nullptr;
			if (!ChildDependency || ChildDependency->bIsExternalContainer || !ChildDependency->ChunkDependencies.Contains(BaseDependency->ChunkId))
			{
				continue;
			}
			++NumChildren;
			for (const FCookedPackage* CookedPackage : Child->Packages)
			{
				if (const FShaderMapAssetAssociations::FAssociatedAssetData* AssetData = ShaderMapAssetAssociations.FindAsset(CookedPackage->PackageName))
				{
					for (const FShaderHash& ShaderMapHash : AssetData->ShaderMaps)
					{
						if (IADShaderMaps.Contains(ShaderMapHash))
						{
							SharedShaderMaps.Add(ShaderMapHash);
						}
					}
				}
			}
		}

		// The IAD container drops whatever the base and its ancestors hold: it requires the base installed, so they are all parents for dedup
		IADDependency->ChunkDependencies.Add(BaseDependency->ChunkId);
		IADDependency->ChunkDependencies.Append(BaseDependency->ChunkDependencies);
		Promotion.ShaderMaps.Append(SharedShaderMaps);
		UE_LOGF(LogIoStore, Display, "IAD split: '%ls' shares %d of %d shadermaps with %d resident children of '%ls'; those are assigned to the base and the rest stay on demand.",
			*IADContainer->Name.ToString(), SharedShaderMaps.Num(), IADShaderMaps.Num(), NumChildren, *Base->Name.ToString());
	}
}

void FIoStoreShaderLibraryProcessor::BuildContainerTargetChunkDependencies(const FContainerTargetSpec* ContainerTarget)
{
	if (UChunkDependencyInfo* DependencyInfo = GetMutableDefault<UChunkDependencyInfo>())
	{
		FContainerChunkDependency& ContainerChunkDependency = ContainerTargetToChunkDependencies.Add(ContainerTarget);

		FString ContainerTargetChunkIdSuffix;
		bool bHasChunkId = FShaderLibraryNameInfo::ParsePakChunkId(ContainerTarget->Name.ToString(), ContainerChunkDependency.ChunkId, ContainerTargetChunkIdSuffix);
		if (!bHasChunkId)
		{
			// Named (non-numeric) containers don't parse to a chunk ID via the name. Fall back to the resolver so they
			// participate in dep-tree dedup against their parent chunks instead of producing a bloated library.
			const int32 ResolvedChunkId = GetContainerChunkId(*ContainerTarget);
			if (ResolvedChunkId != INDEX_NONE)
			{
				ContainerChunkDependency.ChunkId = ResolvedChunkId;
				bHasChunkId = true;
			}
		}
		if (bHasChunkId)
		{
			// Get chunk dependency tree to determine what shadermaps are already included in a parent chunk
			DependencyInfo->GetOrBuildChunkDependencyGraph(ContainerChunkDependency.ChunkId);
			DependencyInfo->GetChunkDependencies(ContainerChunkDependency.ChunkId, ContainerChunkDependency.ChunkDependencies);
			ContainerChunkDependency.ChunkDependencies.Remove(ContainerChunkDependency.ChunkId);
			// External containers (IAD or Optional) are not guaranteed to be installed alongside their dependent chunks,
			// so they must not act as parent dedup sources for shadermaps in child chunks.
			ContainerChunkDependency.bIsExternalContainer = IsExternalContainer(*ContainerTarget);

			// Log information about chunk dependencies for shader library
			UE_LOGF(LogIoStore, Display, "Processing chunk dependency for container '%ls': ChunkId=%d, bIsExternalContainer=%ls, ChunkDependencies=(%ls)",
				*ContainerTarget->Name.ToString(), ContainerChunkDependency.ChunkId, ContainerChunkDependency.bIsExternalContainer ? TEXT("Yes") : TEXT("No"),
				*PrintChunkDependenciesToString(ContainerChunkDependency.ChunkDependencies));
		}
	}
}

bool FIoStoreShaderLibraryProcessor::PreloadShaderArchive(const FContainerTargetFile& TargetFile)
{
	// Preload serialized shader archive for target file
	FShaderLibraryNameInfo LibraryNameInfo;
	FSerializedShaderArchiveBuffer SerializedShaders;
	const bool bIncludeTypeInfo = true;
	if (!LoadSerializedShaders(TargetFile, SerializedShaders, bIncludeTypeInfo, &LibraryNameInfo))
	{
		return false;
	}
	ShaderMapAssetAssociations.Append(SerializedShaders.GetShaderMapAssetAssociations());

	// Append serialized shaders to monolithic library so we can later create new chunks from it
	TUniquePtr<FEditorShaderCodeArchive>& MonolithicShaderArchive = AllMonolithicShaderArchives.FindOrAdd(LibraryNameInfo.GetFormatAndPlatformName());
	if (!MonolithicShaderArchive)
	{
		MonolithicShaderArchive = TUniquePtr<FEditorShaderCodeArchive>(new FEditorShaderCodeArchive(FName(LibraryNameInfo.GetFormatAndPlatformName())));
	}
	MonolithicShaderArchive->AppendFromArchive(SerializedShaders, SerializedShaders.GetShaderCodeView(), ShaderCodeArchive::ECookShaderLibrarySource::CurrentCook);

	// Keep track of old and new pakchunks if debug information is enabled
	if (IsChunkOverrideDebugEnabled())
	{
		AddShaderMapsToPakChunkDebugInfo(TargetFile, SerializedShaders, FName(LibraryNameInfo.GetFormatAndPlatformName()), ChunkAssignment_Old);
	}

	return true;
}

void FIoStoreShaderLibraryProcessor::AddShaderMapsToPakChunkDebugInfo(
	const FContainerTargetFile& TargetFile, const FSerializedShaderArchiveBuffer& SerializedShaders,
	FName FormatAndPlatformName, int32 ChunkAssignmentType)
{
	check(TargetFile.ContainerTarget);
	FMonolithicArchiveDebugInfo& DebugInfo = ChunkAssignmentDebugInfo.FindOrAdd(FormatAndPlatformName);
	for (const FShaderHash& ShaderMapHash : SerializedShaders.ShaderMapHashes)
	{
		FChunkAssignmentInfo& ShaderMapInfo = DebugInfo.ShaderMaps.FindOrAdd(ShaderMapHash);
		if ((ChunkAssignmentType & ChunkAssignment_New) != 0)
		{
			ShaderMapInfo.NewPakChunks.Add(TargetFile.ContainerTarget->Name);
		}
		if ((ChunkAssignmentType & ChunkAssignment_Old) != 0)
		{
			ShaderMapInfo.OldPakChunks.Add(TargetFile.ContainerTarget->Name);
		}
	}
}

void FIoStoreShaderLibraryProcessor::LogShaderRedirectStats() const
{
	if (AdditionalAssignmentPackages.IsEmpty())
	{
		return;
	}

	for (const TPair<const FContainerTargetSpec*, TSet<FName>>& Pair : AdditionalAssignmentPackages)
	{
		const FContainerTargetSpec* DestContainer = Pair.Key;
		const TSet<FName>& RedirectedPackages = Pair.Value;

		// Set of shadermaps already referenced by the destination's own packages, so we can count
		// only the shadermaps that the redirect actually pulled in beyond what was already there.
		TSet<FShaderHash> OwnPackageShaderMaps;
		for (const FCookedPackage* CookedPackage : DestContainer->Packages)
		{
			if (const FShaderMapAssetAssociations::FAssociatedAssetData* AssetData = ShaderMapAssetAssociations.FindAsset(CookedPackage->PackageName))
			{
				for (const FShaderHash& ShaderMapHash : AssetData->ShaderMaps)
				{
					OwnPackageShaderMaps.Add(ShaderMapHash);
				}
			}
		}

		// Walk redirected packages; count shadermaps that the destination wouldn't have included without the redirect.
		// Note: this is an upper bound -- some absorbed shadermaps may still be deduped against chunk-dependency parents
		// during AssignShaderArchives, so the destination's final archive may be slightly smaller than this number suggests.
		TSet<FShaderHash> AbsorbedShaderMaps;
		for (FName RedirectedPackageName : RedirectedPackages)
		{
			if (const FShaderMapAssetAssociations::FAssociatedAssetData* AssetData = ShaderMapAssetAssociations.FindAsset(RedirectedPackageName))
			{
				for (const FShaderHash& ShaderMapHash : AssetData->ShaderMaps)
				{
					if (!OwnPackageShaderMaps.Contains(ShaderMapHash))
					{
						AbsorbedShaderMaps.Add(ShaderMapHash);
					}
				}
			}
		}

		UE_LOGF(LogIoStore, Display,
			"Shader redirect: destination '%ls' absorbed up to %d shadermaps from %d redirected packages (upper bound -- chunk-dependency dedup may reduce the actual delta).",
			*DestContainer->Name.ToString(), AbsorbedShaderMaps.Num(), RedirectedPackages.Num());
	}
}

void FIoStoreShaderLibraryProcessor::LogChunkOverrideStats(FName FormatAndPlatformName)
{
	if (const FMonolithicArchiveDebugInfo* DebugInfo = ChunkAssignmentDebugInfo.Find(FormatAndPlatformName))
	{
		const int32 NumUniqueShaderMaps = DebugInfo->ShaderMaps.Num();

		int32 NumShaderMapCopiesInOldChunks = 0;
		int32 NumShaderMapCopiesInNewChunks = 0;

		for (const TPair<FShaderHash, FChunkAssignmentInfo>& Pair : DebugInfo->ShaderMaps)
		{
			NumShaderMapCopiesInOldChunks += Pair.Value.OldPakChunks.Num();
			NumShaderMapCopiesInNewChunks += Pair.Value.NewPakChunks.Num();
		}

		UE_LOGF(LogIoStore, Display,
			"Shader library collection %ls shadermap stats:\n"
			"  Unique shader maps:              %d\n"
			"  Shader map copies in old chunks: %d (%.3f : 1 ratio)\n"
			"  Shader map copies in new chunks: %d (%.3f : 1 ratio)",
			*FormatAndPlatformName.ToString(),
			NumUniqueShaderMaps,
			NumShaderMapCopiesInOldChunks,
			NumUniqueShaderMaps > 0 ? static_cast<double>(NumShaderMapCopiesInOldChunks) / static_cast<double>(NumUniqueShaderMaps) : 0.0,
			NumShaderMapCopiesInNewChunks,
			NumUniqueShaderMaps > 0 ? static_cast<double>(NumShaderMapCopiesInNewChunks) / static_cast<double>(NumUniqueShaderMaps) : 0.0
		);
	}
}

bool FIoStoreShaderLibraryProcessor::DumpChunkOverrideDebugInfo(FName FormatAndPlatformName, FArchive& Ar)
{
	if (!ChunkAssignmentDebugInfo.Contains(FormatAndPlatformName))
	{
		return false;
	}

	// Generate debug output text
	FUtf8String DebugOutput;

	auto AppendPakChunkNames = [&DebugOutput](const UTF8CHAR* InListName, const TArray<FName>& InPakChunks) -> void
		{
			DebugOutput.Appendf(UTF8TEXT("\n  %s: "), InListName);
			if (InPakChunks.IsEmpty())
			{
				DebugOutput.Append(UTF8TEXT("<None>"));
			}
			else
			{
				for (int32 PakChunkIndex = 0; PakChunkIndex < InPakChunks.Num(); ++PakChunkIndex)
				{
					if (PakChunkIndex > 0)
					{
						DebugOutput.Append(UTF8TEXT(", "));
					}
					DebugOutput.Append(TCHAR_TO_UTF8(*InPakChunks[PakChunkIndex].ToString()));
				}
			}
		};

	auto IsAssignmentUnchanged = [](const FChunkAssignmentInfo& InAssignment) -> bool
		{
			if (InAssignment.OldPakChunks.Num() != InAssignment.NewPakChunks.Num())
			{
				return false;
			}
			for (const FName& OldName : InAssignment.OldPakChunks)
			{
				if (!InAssignment.NewPakChunks.Contains(OldName))
				{
					return false;
				}
			}
			return true;
		};

	TOptional<int32> MaxNumIoChunksPerShadermap, MinNumIoChunksPerShadermap;
	uint64 TotalNumberOfIoChunksReferences = 0; // Used to determine average number of IoChunks per shadermap

	const FMonolithicArchiveDebugInfo& DebugInfo = ChunkAssignmentDebugInfo[FormatAndPlatformName];
	for (const TPair<FShaderHash, FChunkAssignmentInfo>& Pair : DebugInfo.ShaderMaps)
	{
		DebugOutput.Appendf("Shadermap %s", TCHAR_TO_UTF8(*Pair.Key.ToString()));
		{
			// Print old and new containers this shadermap resides in
			if (IsAssignmentUnchanged(Pair.Value))
			{
				AppendPakChunkNames(UTF8TEXT("Unchanged"), Pair.Value.OldPakChunks);
			}
			else
			{
				AppendPakChunkNames(UTF8TEXT("Old"), Pair.Value.OldPakChunks);
				AppendPakChunkNames(UTF8TEXT("New"), Pair.Value.NewPakChunks);
			}

			// Print IoChunks used by current shadermap
			DebugOutput.Append(UTF8TEXT("\n  IoChunks: "));
			if (const TArray<FIoChunkId>* IoChunkIds = ShaderMapToGroupChunkIds.Find(Pair.Key))
			{
				TotalNumberOfIoChunksReferences += static_cast<uint64>(IoChunkIds->Num());
				MaxNumIoChunksPerShadermap = FMath::Max<int32>(MaxNumIoChunksPerShadermap.Get(0), IoChunkIds->Num());
				MinNumIoChunksPerShadermap = FMath::Min<int32>(MinNumIoChunksPerShadermap.Get(MAX_int32), IoChunkIds->Num());

				for (int32 IoChunkIndex = 0; IoChunkIndex < IoChunkIds->Num(); ++IoChunkIndex)
				{
					if (IoChunkIndex > 0)
					{
						DebugOutput.Append(UTF8TEXT(", "));
					}
					DebugOutput.Append(TCHAR_TO_UTF8(*LexToString((*IoChunkIds)[IoChunkIndex])));
				}
			}
			else
			{
				DebugOutput.Append(UTF8TEXT("<None>"));
			}
		}
		DebugOutput.Append("\n\n");
	}

	const double AvgNumIoChunksPerShadermap = DebugInfo.ShaderMaps.Num() > 0 ? static_cast<double>(TotalNumberOfIoChunksReferences) / static_cast<double>(DebugInfo.ShaderMaps.Num()) : 0.0;

	// Write stats
	FUtf8String StatsOutput;

	StatsOutput.Appendf(
		UTF8TEXT("------------------------------------------\n")
		UTF8TEXT("Stats\n")
		UTF8TEXT("  Minimum IoChunks per shadermap: %d\n")
		UTF8TEXT("  Average IoChunks per shadermap: %.2f\n")
		UTF8TEXT("  Maximum IoChunks per shadermap: %d\n")
		UTF8TEXT("------------------------------------------\n\n"),
		MinNumIoChunksPerShadermap.Get(0),
		AvgNumIoChunksPerShadermap,
		MaxNumIoChunksPerShadermap.Get(0)
	);

	// Write debug output to file
	Ar.Serialize(StatsOutput.GetCharArray().GetData(), StatsOutput.Len() * sizeof(UTF8CHAR));
	Ar.Serialize(DebugOutput.GetCharArray().GetData(), DebugOutput.Len() * sizeof(UTF8CHAR));

	return true;
}

bool FIoStoreShaderLibraryProcessor::AssignShaderArchives(const FContainerTargetFile& TargetFile)
{
	// Convert shader format and platform name from *.ushaderbytecode filename
	FShaderLibraryNameInfo LibraryNameInfo;
	if (!ParseIoStoreShaderLibraryName(LibraryNameInfo, *TargetFile.NormalizedSourcePath))
	{
		return false;
	}

	// Get container for current target file and extract ChunkId from it
	const FContainerTargetSpec* ContainerTarget = TargetFile.ContainerTarget;
	check(ContainerTarget);

	// Gather all package names in container target
	TSet<FName> PackagesInChunk;
	for (const FCookedPackage* CookedPackage : ContainerTarget->Packages)
	{
		PackagesInChunk.Add(CookedPackage->PackageName);
	}

	// Pull in packages redirected here by BuildShaderAssignmentRedirects.
	if (const TSet<FName>* RedirectedPackages = AdditionalAssignmentPackages.Find(ContainerTarget))
	{
		PackagesInChunk.Append(*RedirectedPackages);
	}

	// Split IAD pair: the base also filters the IAD container's packages but keeps only its own and the promoted shadermaps (see below).
	// Own is everything in PackagesInChunk at this point, including packages redirected here.
	const FIADSplitPromotion* SplitPromotion = IADSplitPromotions.Find(ContainerTarget);
	TSet<FShaderHash> OwnShaderMaps;
	if (SplitPromotion)
	{
		for (FName PackageName : PackagesInChunk)
		{
			if (const FShaderMapAssetAssociations::FAssociatedAssetData* AssetData = ShaderMapAssetAssociations.FindAsset(PackageName))
			{
				OwnShaderMaps.Append(AssetData->ShaderMaps);
			}
		}
		PackagesInChunk.Append(SplitPromotion->IADPackages);
	}

	// Gather all chunk dependencies to deduplicate redundant shadermap entries
	FContainerChunkDependency* ContainerChunkDependency = ContainerTargetToChunkDependencies.Find(ContainerTarget);

	// Lambda to determine what shadermaps to exclude from current target file to deduplicate them across their chunk dependency tree
	auto ExcludeShaderMap = [this, ContainerChunkDependency, ContainerTarget](const FShaderHash& ShaderMapHash) -> bool
		{
			// Check if shadermap hash is already stored in any of the current container's chunk dependencies
			for (int32 ChunkDependencyId : ContainerChunkDependency->ChunkDependencies)
			{
				if (const FContainerShaderArchives* ContainerInfo = this->ChunkIdToContainerInfo.Find(ChunkDependencyId))
				{
					for (const FSerializedShaderArchiveBuffer* ShaderArchive : ContainerInfo->AssignedSerializedShaders)
					{
						if (ShaderArchive->ShaderMapHashes.Contains(ShaderMapHash))
						{
							// Found shadermap in a container that is a parent of the current container, so exclude this shadermap from assigning it to this one
							return true;
						}
					}
				}
			}
			return false;
		};

	// Build intermediate shader archive and assign relevant shaders from preloaded serialized shaders
	const FString FormatAndPlatformName = LibraryNameInfo.GetFormatAndPlatformName();

	// Detect whether this target file is the configured FormatTargetContainer override for its format.
	// Override targets pull every shader for the format, regardless of asset associations or chunk dependency tree,
	// and must not act as a dedup parent (since their content doesn't reflect "what packages in this chunk reference").
	bool bIsFormatOverrideTarget = false;
	if (FContainerTargetSpec* const* OverrideTarget = FormatToOverrideContainer.Find(FormatAndPlatformName))
	{
		bIsFormatOverrideTarget = (*OverrideTarget == ContainerTarget);
	}

	if (TUniquePtr<FEditorShaderCodeArchive>* FoundMonolithicShaderArchive = AllMonolithicShaderArchives.Find(FormatAndPlatformName))
	{
		FEditorShaderCodeArchive* MonolithicShaderArchive = FoundMonolithicShaderArchive->Get();
		check(MonolithicShaderArchive);

		TUniquePtr<FEditorShaderCodeArchive> NewChunkShaderArchive;
		if (bIsFormatOverrideTarget)
		{
			// Override path: take every asset and every shadermap for this format. The override container becomes
			// the sole destination for the format's shaders, so neither the per-package filter nor the parent-chunk
			// dedup applies. CreateArchiveFromFilteredAssets is private on FEditorShaderCodeArchive, so we go through
			// the public CreateNamedChunk and feed it the union of every package across every container -- which makes
			// the asset-name filter inside CreateNamedChunk pass for every shadermap referenced by any package.
			NewChunkShaderArchive = MonolithicShaderArchive->CreateNamedChunk(
				LibraryNameInfo.ChunkName, AllPackagesAcrossContainers);
		}
		else
		{
			// Normal path: create new chunk for packages.
			// All containers were added to ContainerTargetToChunkDependencies by the ProcessShaderLibraries's call to BuildContainerTargetChunkDependencies before calling AssignShaderArchives.
			FShaderMapAssetAssociations::FShaderMapFilterFunction ShaderMapFilterFunction =
				ensureMsgf(ContainerChunkDependency != nullptr, TEXT("Failed to find container chunk dependency information for container target '%s'"), *ContainerTarget->Name.ToString())
					? ExcludeShaderMap
					: FShaderMapAssetAssociations::FShaderMapFilterFunction(nullptr);
			if (SplitPromotion)
			{
				ShaderMapFilterFunction = [ParentFilter = MoveTemp(ShaderMapFilterFunction), OwnShaderMaps = MoveTemp(OwnShaderMaps), SplitPromotion](const FShaderHash& ShaderMapHash) -> bool
					{
						if (ParentFilter && ParentFilter(ShaderMapHash))
						{
							return true;
						}
						return !OwnShaderMaps.Contains(ShaderMapHash) && !SplitPromotion->ShaderMaps.Contains(ShaderMapHash);
					};
			}
			NewChunkShaderArchive = MonolithicShaderArchive->CreateNamedChunk(LibraryNameInfo.ChunkName, PackagesInChunk, ShaderMapFilterFunction);
		}
		check(NewChunkShaderArchive);

		// Convert constructed intermediate shader archive to final serialized archive with flat buffer
		TUniquePtr<FSerializedShaderArchiveBuffer> AssignedShaderArchive = TUniquePtr<FSerializedShaderArchiveBuffer>(new FSerializedShaderArchiveBuffer());
		{
			if (AssignedShaderArchive->LoadFromEditorArchive(*NewChunkShaderArchive))
			{
				// Log stats and debug info for newly assigned shader archive. Without pakchunk override, this is only logged during cooking; see SaveShaderCodeChunk().
				NewChunkShaderArchive->DumpStatsAndDebugInfo();
			}
			else
			{
				UE_LOGF(LogIoStore, Error, "Monolithic shader library '%ls' exceeds the %.1f GiB flat-code cap; shaders will be dropped and the library not built. Raise FSerializedShaderArchiveBuffer::MaxFlatShaderCodeSize or split the content.", *LibraryNameInfo.GetLibraryName(), (double)FSerializedShaderArchiveBuffer::MaxFlatShaderCodeSize / (1024.0 * 1024.0 * 1024.0));
				return false;
			}

			// Link shader archive to current container chunk dependency if this is not an external container, i.e. no OnDemand or Optional ID suffix.
			// This information can be retrieved by subsequent shader archives in `ExcludeShaderMap` using their chunk dependency IDs
			// to check what shadermaps are already contained in their parent chunks to deduplicate them.
			// Override targets are excluded: they hold every shader for their format, not the natural per-package
			// subset, so they would mis-represent "what shadermaps a parent chunk normally contains".
			if (!bIsFormatOverrideTarget && ContainerChunkDependency && ContainerChunkDependency->ChunkId != INDEX_NONE && !ContainerChunkDependency->bIsExternalContainer)
			{
				FContainerShaderArchives& ContainerInfo = ChunkIdToContainerInfo.FindOrAdd(ContainerChunkDependency->ChunkId);
				ContainerInfo.AssignedSerializedShaders.Add(AssignedShaderArchive.Get());
			}

			// Keep track of old and new pakchunks if debug information is enabled
			if (IsChunkOverrideDebugEnabled())
			{
				AddShaderMapsToPakChunkDebugInfo(TargetFile, *AssignedShaderArchive, FName(FormatAndPlatformName), ChunkAssignment_New);
			}
		}
		AllAssignedSerializedShaders.Add(&TargetFile, MoveTemp(AssignedShaderArchive));
	}
	else
	{
		UE_LOGF(LogIoStore, Error, "Could not find monolithic shader archive for format '%ls'", *FormatAndPlatformName);
		return false;
	}
	return true;
}

#endif // WITH_EDITORONLY_DATA

void FIoStoreShaderLibraryProcessor::FlushCodeIoChunks(FContainerTargetSpec* ContainerTarget, FIoStoreShaderLibraryOutput& Output, FShaderInfo::EShaderType ShaderType, bool bLinkShaderMaps)
{
	TSet<FShaderInfo*>& ContainerTargetShaderInfos = ContainerTargetToShaderLibrary.FindOrAdd(ContainerTarget);

	for (const FShaderGroupIoChunk& CodeChunk : CodeIoChunks)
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
				UE_LOGF(LogIoStore, Error, "Collision of two shader code chunks, same Id (%ls), different code. Packaged game will likely crash, not being able to decompress the shaders.", *LexToString(ShaderChunkId));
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

		ContainerTargetShaderInfos.Add(ShaderInfo);
	}

	if (bLinkShaderMaps)
	{
		for (FShaderGroupIoChunkMap& ShaderMap : CodeIoChunkMaps)
		{
			TArray<FIoChunkId>& ShaderMapChunkIds = ShaderMapToGroupChunkIds.FindOrAdd(ShaderMap.ShaderMapHash);
			ShaderMapChunkIds.Append(MoveTemp(ShaderMap.ShaderGroupChunkIds));
		}
	}

	// Reset intermediate data for processing target files
	CodeIoChunks.Empty();
	CodeIoChunkMaps.Empty();
}

// Adds a new entry of type EContainerChunkType::ShaderCode to the specified container target
static void AddShaderCodeToContainerTarget(FContainerTargetSpec* ContainerTarget, const FShaderInfo& ShaderInfo)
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
	if (const FShaderMapAssetAssociations::FAssociatedAssetData* FindAssetData = ShaderMapAssetAssociations.FindAsset(Package->PackageName))
	{
		for (const FShaderHash& ShaderMapHash : FindAssetData->ShaderMaps)
		{
			const TArray<FIoChunkId>* FindChunkIds = ShaderMapToGroupChunkIds.Find(ShaderMapHash);
			if (!FindChunkIds)
			{
				UE_LOGF(LogIoStore, Warning, "Package '%ls' in '%ls' referencing missing shader map '%ls'", *Package->PackageName.ToString(), *ContainerTargetName.ToString(), *ShaderMapHash.ToString());
				continue;
			}
			Package->ShaderMapHashes.Add(ShaderMapHash);

			for (const FIoChunkId& ShaderChunkId : *FindChunkIds)
			{
				FShaderInfo* ShaderInfo = ChunkIdToShaderInfoMap.FindRef(ShaderChunkId);
				if (!ShaderInfo)
				{
					UE_LOGF(LogIoStore, Warning, "Package '%ls' in '%ls' referencing missing shader with chunk id '%ls'", *Package->PackageName.ToString(), *ContainerTargetName.ToString(), *LexToString(ShaderChunkId));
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
	const TSet<FShaderInfo*>* FoundContainerShaderLibraryShaders = ContainerTargetToShaderLibrary.Find(ContainerTarget);
	if (!FoundContainerShaderLibraryShaders)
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

	for (FShaderInfo* ShaderInfo : *FoundContainerShaderLibraryShaders)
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

				for (const FCookedPackage* Package : ShaderInfo->ReferencedByPackages)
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
