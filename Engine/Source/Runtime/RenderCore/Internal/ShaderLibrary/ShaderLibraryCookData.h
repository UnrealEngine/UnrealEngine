// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Hash/ShaderHash.h"
#include "Memory/CompositeBuffer.h"
#include "ShaderLibrary/ShaderLibraryMetadata.h"
#include "IO/IoHash.h"
#include "ShaderMapAssetAssociation.h"
#include "UObject/NameTypes.h"

class FArchive;
class ITargetPlatform;
struct FArchiveCookContext;
class FShaderMapResourceCode;
namespace UE::Cook { class ICookArtifactView; enum class EPackagingSystem; }
namespace UE::Cook::Artifact { struct FUpdateOplogPackagesContext; }

/** First authoritative save: map identity in both modes, resource descriptions only for code-file-free output. */
struct FShaderLibraryCapturedMap
{
	FString LibraryName;
	FName FormatName;
	FShaderHash ResourceHash;
	TArray<FShaderLibraryResourceDescriptor> Shaders;
};

struct FShaderLibraryCaptureOutput
{
	FName PackageName;
	TArray<FShaderLibraryCapturedMap> Maps;
};

#if WITH_EDITORONLY_DATA
void ForEachAssetReferencingShaderTypeMetadata(const FSerializedShaderArchive& Metadata,
	uint64 ShaderTypeHash, FShaderMapAssetAssociations::FAssetFilterFunctionRef Callback);
#endif

#if WITH_EDITOR
struct FShaderCodeStats;

void InitializeShaderLibraryMetadataReferences(FSerializedShaderArchive& Metadata);
void UpdateShaderLibraryMetadataReferences(FSerializedShaderArchive& Metadata,
	UE::Cook::Artifact::FUpdateOplogPackagesContext& Context);

/** Previous-map insertion, shared by owning file population and metadata-only Zen population. */
int32 MergePreviousShaderMapMetadata(FSerializedShaderArchive& Target,
	const FSerializedShaderArchive& Source, int32 SourceMapIndex,
	ShaderCodeArchive::ECookShaderLibrarySource CookSource,
	TArray<TPair<int32, int32>>& OutInstalledSourceAndTargetShaders, FShaderCodeStats* OutStats);

/** Exact published reusable state for one format; Stage views are retained, not merged as incremental input. */
struct FShaderLibraryPublishedInput
{
	FName FormatName;
	uint32 ResourceHeaderSize = 0;
	FShaderLibraryMetadataState Reusable;
	TArray<FShaderLibraryStageMetadata> StageViews;
};

/** One completed cook output, without a whole-library shader-body buffer. */
struct FShaderLibraryPreparedOutput
{
	FString LibraryName;
	FName FormatName;
	uint32 ResourceHeaderSize = 0;
	FShaderLibraryMetadataState Reusable;
	TArray<FShaderLibraryStageMetadata> StageViews;
	/** Chunk-generation sizing handoff; final publication uses StageViews instead. */
	int32 GeneratedChunkId = INDEX_NONE;
	int64 GeneratedChunkBytes = 0;
	TArray<FShaderHash> CurrentGlobalMaps;
	TMap<FIoHash, FCompositeBuffer> ReadyResources;
};

RENDERCORE_API bool FinishPopulateShaderLibraryFromMetadata(const ITargetPlatform* TargetPlatform,
	const FString& LibraryName, const FString& StableInfoDir, bool bInitializeReferenceTracking,
	TArray<FShaderLibraryPublishedInput>&& PublishedInputs);
RENDERCORE_API bool TakePreparedShaderLibraryOutput(const FString& LibraryName, FName FormatName, FShaderLibraryPreparedOutput& Out);

/** Borrowed only for synchronous, quiescent end-cook publication; invalidated by library mutation. */
struct FShaderLibraryPublicationSource
{
	FString LibraryName;
	FName FormatName;
	uint32 ResourceHeaderSize = 0;
	FIoHash MetadataInputHash;
	const FShaderLibraryMetadataState* Reusable = nullptr;
	TConstArrayView<FShaderLibraryStageMetadata> StageViews;
	TConstArrayView<FShaderHash> CurrentGlobalMaps;
};

RENDERCORE_API bool PrepareShaderLibraryPublicationSources(const ITargetPlatform* TargetPlatform,
	const FString& LibraryName, const FString& CodeDir, const FString& MetadataDir,
	UE::Cook::EPackagingSystem PackagingSystem, TArray<FString>& OutStableFiles,
	TArray<FShaderLibraryPublicationSource>& OutSources, FString& OutError);
RENDERCORE_API bool PrepareShaderLibraryPublication(const ITargetPlatform* TargetPlatform,
	const FString& LibraryName, FName FormatName, FShaderLibraryPreparedOutput& OutOutput, FString& OutError);

RENDERCORE_API void InitShaderLibraryCookingWithoutCodeFiles(UE::Cook::ICookArtifactView* CookArtifactReader);
RENDERCORE_API void BeginShaderLibraryCapture(FArchiveCookContext* Context, FName PackageName, const ITargetPlatform* TargetPlatform, TConstArrayView<FName> ShaderFormats);
RENDERCORE_API bool TakeShaderLibraryCapture(FArchiveCookContext* Context, FShaderLibraryCaptureOutput& Out);
bool AddShaderCodeWithCapture(EShaderPlatform ShaderPlatform, const FShaderMapResourceCode* Code,
	const FShaderMapAssetPaths& AssociatedAssets, FArchive& Ar);
#endif
