// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AutoRTFM/Defines.h"
#include "Containers/VersePath.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectMacros.h"
#include "UObject/SoftObjectPath.h"
#include "uLang/CompilerPasses/CompilerTypes.h"
#include "uLang/Diagnostics/Diagnostics.h"

#include "ISolarisRuntime.generated.h"

class FPackagePath;
class ISolExecutionContext;
class UClass;
class UVerseClass;
class UVerseDebugData;
class UVerseDigest;
struct FSolMethodDiagnosticLocus;
typedef TMap<uLang::CUTF8String, TSet<FName>> FVersePathAssetPathMap;
typedef TMap<FString, TSet<FPrimaryAssetId>> FVersePathPreloadPathMap;
// Verse path -> object paths of the assets it requests for preload, before AssetRegistry resolution
typedef TMap<FString, TSet<FSoftObjectPath>> FVersePathPreloadObjectPathMap;

// One Verse definition's DIRECT (single-hop) dependencies
struct FVersePathDeps
{
	TSet<FName> DirectAssets;
	// (VersePackageName, VerseScopePath) of each directly-referenced definition.
	TArray<TPair<FName, uLang::CUTF8String>> DefinitionEdges;
	// Assets inherited from a circular definition this node participates in.
	TSet<FName> CircularAssets;
};
// scopePath -> its direct deps. Parallel to FVersePathAssetPathMap
typedef TMap<uLang::CUTF8String, FVersePathDeps> FVersePathDepsMap;

namespace Verse
{
struct FDiagnostic;

// Status of a Verse package in memory
enum class EVersePackageCompiled : uint8
{
	None,
	Compiled,
	Loaded
};

}
using FSolDiagnostic = Verse::FDiagnostic;

typedef TFunction<void(UObject* /*Loaded Assset*/)> FVerseAssetLoadedCallback;

#if WITH_EDITORONLY_DATA
struct FModuleScopedInstance
{
	UE::Core::FVersePath VersePath;
	UVerseClass* PropertyClass;
	UObject* Object;
};
#endif

USTRUCT()
struct FVersionedDigestCode
{
	GENERATED_BODY()
	
	UPROPERTY()
	FString ProjectName;

	UPROPERTY()
	TArray<uint8> Code;

	UPROPERTY()
	uint32 EffectiveVerseVersion{};

	UPROPERTY()
	TArray<FName> DependencyPackageNames;
};

class ISolarisRuntime
{
public:
	virtual UPackage* CreateUClassPackage(const TCHAR* UClassPackagePath) = 0;
	virtual void AddCompiledUPackage(UPackage* Package) = 0;

	virtual bool IsFullyLinked() const = 0;

#if WITH_VERSE_COMPILER
	virtual bool TryLink(TArray<FSolDiagnostic>& OutDiagnostics, bool bRequireCompleteLink = false) = 0;
	virtual void GetLinkStatus(TArray<FSolDiagnostic>& OutDiagnostics) = 0;
	virtual bool ForceLinking(TArray<FSolDiagnostic>& OutDiagnostics) = 0;
	virtual void DeleteAllLinkTasks() = 0;
	virtual void GatherAllGeneratedTypesForPackage(FName VersePackageName, TArray<UObject*>& OutGeneratedTypes) const = 0;
	virtual void GatherCookedVersePackagesForHotReload(TSet<FName>* InExcludeVersePackages = nullptr) = 0;
	AUTORTFM_DISABLE virtual void LoadCookedVersePackagesForHotReload() = 0;
	
	/**
	 * Gets digest code for existing (compiled) package
	 * @param PackageName Name of the package to get the digest code for
	 * @return Digest code for the provided package name
	 */
	virtual TOptional<FVersionedDigestCode> GetDigestCodeForPackage(FName VersePackageName) const = 0;
	virtual TOptional<FVersionedDigestCode> GetPublicAndEpicInternalDigestCodeForPackage(FName VersePackageName) const = 0;
	virtual UObject* GetDebugDataForPackage(FName VersePackageName) const = 0;
	AUTORTFM_OVERRIDE_MAY_DISABLE virtual void ResetDebugDatabase() = 0;
	virtual bool HasDebugDatabase() const = 0;
#if WITH_EDITORONLY_DATA
	virtual void AddActiveDeadClass(UVerseClass* MissingClass) = 0;
	virtual void ClearActiveDeadClasses() = 0;
#endif // WITH_EDITORONLY_DATA
#endif // WITH_VERSE_COMPILER
	AUTORTFM_OVERRIDE_MAY_DISABLE virtual void DebugDataLoaded(FName VersePackageName, UVerseDebugData* DebugData) = 0;

	// Copies an assets package's manifest out of a cooked digest into storage that survives the package being unloaded
	AUTORTFM_OVERRIDE_MAY_DISABLE virtual void CacheManifestFromDigest(FName VersePackageName, const UVerseDigest* Digest) = 0;

	virtual Verse::EVersePackageCompiled IsCompiled(FName VersePackageName) const = 0;

	virtual UObject* GetInstantiationOuter() const = 0;
	virtual EObjectFlags GetInstantiationFlags() const = 0;
	AUTORTFM_OVERRIDE_MAY_DISABLE virtual void ReleasePackage(FName VersePackageName) = 0;

#if WITH_EDITORONLY_DATA && WITH_VERSE_BPVM
	AUTORTFM_DISABLE virtual void GatherAllModuleScopedInstances(TArray<FModuleScopedInstance>& OutInstances, UClass* SubTypeOf = nullptr, FName VersePackageNameToFilterBy = NAME_None) const = 0;
	AUTORTFM_DISABLE virtual void GatherAllEditableClasses(TArray<UVerseClass*>& OutClasses, UClass* SubTypeOf = nullptr, FName VersePackageNameToFilterBy = NAME_None) const = 0;
#endif

	virtual void EnqueueReinstancingTask(UClass* OldClass, UVerseClass* NewClass) = 0;
	virtual void ProcessReinstancingQueue() = 0;

	virtual bool GetAssetPackageExports(const FName VersePackageName, FVersePathAssetPathMap& OutAssetExports) = 0;
	virtual bool SetAssetPackageExports(const FName VersePackageName, const FVersePathAssetPathMap& AssetExports) = 0;
	virtual bool GetPackageAssetDependencies(const FName VersePackageName, TArray<FName>& OutAssetDependencies) = 0;
	virtual bool SetPackageAssetDependencies(const FName VersePackageName, const TArray<FName>& UsedAssets) = 0;	
	virtual bool SetAssetGraph(const FName VersePackageName, const FVersePathDepsMap& AssetGraph) = 0;
	virtual bool GetVersePathDirectDependencies(const FName VersePackageName, const uLang::CUTF8String& VerseScopePath, TSet<FName>& OutDirectAssets, TArray<TPair<FName, uLang::CUTF8String>>& OutDefinitionEdges) = 0;	
	virtual bool GetVersePathAssetDependencies(const FName VersePackageName, const uLang::CUTF8String& VerseScopePath, int32 MaxDepth, TSet<FName>& OutAssetPackages) = 0;
	virtual bool GetVersePathsReferencingAsset(const FName AssetPackageName, int32 MaxDepth, TArray<TPair<FName, uLang::CUTF8String>>& OutVersePaths) = 0;
	virtual void GetAllCompiledPackageNames(TArray<FName>& OutPackageNames) = 0;
	virtual bool GetVerseClassAssetDependencies(const UClass* VerseClass, int32 MaxDepth, TSet<FName>& OutAssetPackages) = 0;
	virtual bool GetPackagePluginDependencies(const FName VersePackageName, TArray<FName>& OutPluginDependencies) = 0;
	virtual bool SetPackagePluginDependencies(const FName VersePackageName, const TArray<FName>& PluginDependencies) = 0;
	virtual bool GetPackagePreloadExports(const FName VersePackageName, FVersePathPreloadPathMap& OutAssetExports) = 0;
	virtual bool SetPackagePreloadExports(const FName VersePackageName, const FVersePathPreloadPathMap& AssetExports) = 0;
	virtual bool SetPackagePreloadExportObjectPaths(const FName VersePackageName, const FVersePathPreloadObjectPathMap& ObjectPaths) = 0;
	virtual bool GetPackagePreloadDependencies(const FName VersePackageName, TSet<FPrimaryAssetId>& OutPreloadDependencies) = 0;
	virtual bool SetPackagePreloadDependencies(const FName VersePackageName, const TSet<FPrimaryAssetId>& PreloadDependencies) = 0;

	virtual bool GetPackageExportedMetadata(const FName VersePackageName, uLang::TArray<uLang::SExportedMetadata>& OutEntries) = 0;

	/**
		* Sets the `exported_metadata` usage information in the cache. Pass an empty array to `Entries` to remove an entry from the cache entirely.
		*
		* @param VersePackageName	The package to add an entry in the cache for.
		* @param Entries 			The list of things that are referencing `exported_metadata` definitions for the given package.
		*
	 * @return 					`true` if the entry had its cache cleared successfully, `false` otherwise.
	 */
	virtual bool SetPackageExportedMetadata(const FName VersePackageName, const uLang::TArray<uLang::SExportedMetadata>& Entries) = 0;
	virtual uLang::TArray<uLang::SExportedMetadata> GetAllExportedMetadata() = 0;
	virtual int32 ClearAllPackagesExportedMetadata() = 0;

#if WITH_VERSE_COMPILER
	/**
	 * Gets the diagnostics recorded when the package was last compiled from source. Incremental builds
	 * skip unchanged packages, so these are replayed on behalf of a package that was not recompiled.
	 *
	 * @return `true` if the package is in the cache, `false` otherwise.
	 */
	virtual bool GetPackageBuildDiagnostics(const FName VersePackageName, TArray<FSolDiagnostic>& OutDiagnostics) = 0;

	/**
	 * Records the diagnostics a package produced when compiled from source. Pass an empty array to clear
	 * them, which is how a package that no longer warns stops replaying its old warnings.
	 *
	 * @return `false` if the package is unknown, in which case nothing is stored.
	 */
	virtual bool SetPackageBuildDiagnostics(const FName VersePackageName, const TArray<FSolDiagnostic>& Diagnostics) = 0;

	/**
	 * Gets the statistics the package contributed at its last compile from source, replayed by a build
	 * that compiles nothing and so never runs semantic analysis.
	 *
	 * @return `true` if the package is in the cache, `false` otherwise.
	 */
	virtual bool GetPackageBuildStatistics(const FName VersePackageName, uLang::SBuildStatistics& OutStatistics) = 0;

	/**
	 * Records what a package contributed. Pass a default-constructed value to clear, which is how deleted
	 * definitions stop replaying their old counts.
	 *
	 * @return `false` if the package is unknown, in which case nothing is stored.
	 */
	virtual bool SetPackageBuildStatistics(const FName VersePackageName, const uLang::SBuildStatistics& Statistics) = 0;
#endif // WITH_VERSE_COMPILER

	virtual bool GetPackagePersistentWeakMaps(const FName VersePackageName, TArray<FName>& OutWeakMaps, TArray<FName>& OutExternalWriteWeakMaps) = 0;

	/**
	 * Records the module-scoped persistent `var`s declared by a package. Pass empty arrays to clear a package
	 * that no longer declares any. Only packages compiled as source declare weak maps, so packages that were
	 * not rebuilt must be left alone rather than cleared - retaining their entries is what keeps the totals
	 * complete across incremental builds.
	 *
	 * @param VersePackageName			The package to record the weak maps for.
	 * @param WeakMaps					Every persistent `var` the package declares, by full Verse path.
	 * @param ExternalWriteWeakMaps		The subset of `WeakMaps` that is externally writable.
	 *
	 * @return							`true` if the entry already existed, `false` otherwise.
	 */
	virtual bool SetPackagePersistentWeakMaps(const FName VersePackageName, const TArray<FName>& WeakMaps, const TArray<FName>& ExternalWriteWeakMaps) = 0;
};
