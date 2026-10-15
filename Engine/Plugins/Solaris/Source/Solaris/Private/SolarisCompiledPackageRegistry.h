// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "ISolarisRuntime.h"
#include "SolBuildDiagnostic.h"
#include "UObject/CoreRedirects.h"
#include "UObject/GCObject.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/CompilerPasses/CompilerTypes.h"

class UPackage;
class UVerseClass;
class UVerseDigest;
class FSolarisRuntime;
enum class EVerseDigestVariant : uint8;
enum class EVersePackageCompiled : uint8;

struct FCompiledPackageRegistry : FGCObject
{
	AUTORTFM_DISABLE FCompiledPackageRegistry();
	AUTORTFM_DISABLE ~FCompiledPackageRegistry();

	// The compiled package registry holds digests and types for external packages in Verse builds.
	// A compiled Verse package can come from the compiler, when uncooked, or from the loader, when cooked.
	// Cooked packages can be loaded when mounting a plugin in editor builds, or by VHR in server builds.

	// Records digests and types for cooked packages.
	AUTORTFM_DISABLE void AddEmptyPackage(FName VersePackageName);
	AUTORTFM_DISABLE void AddCompiledUPackage(UPackage* Package);

	// Records digests and types for uncooked packages.
	AUTORTFM_DISABLE void SetGeneratedTypes(FName VersePackageName, const TArray<TObjectPtr<UObject>>& Types, const TArray<FCoreRedirect>& Redirects);
	AUTORTFM_DISABLE void AddDigest(FName VersePackageName, const uLang::CUTF8String& DigestCode, const TCHAR* PackageProjectName, EVerseDigestVariant Variant, uint32 VerseVersion, const TArray<FName>& DigestDependencyPackageNames);

	// Records fingerprint for compiled packages
	const uLang::FSolFingerprint& GetLastBuildFingerprint(FName VersePackageName, const uLang::SBuildParams& BuildParams) const;
	AUTORTFM_DISABLE void SetLastBuildFingerprint(FName VersePackageName, const uLang::FSolFingerprint& Fingerprint, const uLang::SBuildParams& BuildParams);

	// Removes all registered packages in the registry.
	AUTORTFM_DISABLE void Empty();

	// For asset packages, gets the mapping of verse paths to asset paths that a verse path depends on
	// Returns `true` if exports have been set for the asset package, `false` otherwise.
	bool GetAssetPackageExports(FName VersePackageName, FVersePathAssetPathMap& OutAssetExports) const;

	// For asset packages, stores the mapping of verse paths to asset paths that a verse path depends on
	// Returns `true` if the entry exists, `false` otherwise.
	AUTORTFM_DISABLE bool SetAssetPackageExports(FName VersePackageName, const FVersePathAssetPathMap& AssetExports);

	// Records the asset paths used by the compiled verse package (may be empty)
	// Returns `true` if the entry exists, `false` otherwise.
	bool GetPackageAssetDependencies(FName VersePackageName, TArray<FName>& OutAssetDependencies) const;

	// Returns `true` if the entry was created, `false` otherwise.
	AUTORTFM_DISABLE bool SetPackageAssetDependencies(FName VersePackageName, const TArray<FName>& AssetDependencies);

	// Stores a package's per-definition direct-deps graph (direct assets + definition edges).
	// Returns `true` if the package existed.
	AUTORTFM_DISABLE bool SetAssetGraph(FName VersePackageName, const FVersePathDepsMap& AssetGraph);

	// Gets one definition's directly-referenced assets and the definitions it directly references.
	// Returns `false` if the definition has no entry.
	bool GetVersePathDirectDependencies(FName VersePackageName, const uLang::CUTF8String& VerseScopePath, TSet<FName>& OutDirectAssets, TArray<TPair<FName, uLang::CUTF8String>>& OutDefinitionEdges) const;

	// Gets the asset packages a definition depends on, up to MaxDepth definition hops (<0 = full closure, 0 = its direct assets only, N = N hops).
	// Returns `false` if the definition has no entry.
	bool GetVersePathAssetDependencies(FName VersePackageName, const uLang::CUTF8String& VerseScopePath, int32 MaxDepth, TSet<FName>& OutAssetPackages) const;

	// Gets every definition that depends on the given asset package.
	// Returns `true` if any were found.
	bool GetVersePathsReferencingAsset(FName AssetPackageName, int32 MaxDepth, TArray<TPair<FName, uLang::CUTF8String>>& OutVersePaths) const;

	// All compiled package names currently in the registry (diagnostics / enumeration).
	void GetAllCompiledPackageNames(TArray<FName>& OutPackageNames) const;

	// Gets the asset packages a generated Verse class (UVerseClass) depends on, up to MaxDepth
	// (as in GetVersePathAssetDependencies). Returns `false` if the class has no matching entry.
	bool GetVerseClassAssetDependencies(const UClass* VerseClass, int32 MaxDepth, TSet<FName>& OutAssetPackages) const;

	// Returns `true` if the entry exists, `false` otherwise.
	bool GetPackageDependencies(const FName VersePackageName, TArray<FName>& OutPackageDependencies) const;

	// Returns `true` if the entry was created, `false` otherwise.
	AUTORTFM_DISABLE bool SetPackageDependencies(const FName VersePackageName, const TArray<FName>& PackageDependencies);

	// Gets the mapping of verse paths to preload paths that a verse path depends on
	// Returns `true` if exports have been set for the asset package, `false` otherwise.
	bool GetPackagePreloadExports(FName VersePackageName, FVersePathPreloadPathMap& OutPreloadExports);

	// Stores the mapping of verse paths to preload paths that a verse path depends on
	// Returns `true` if the entry exists, `false` otherwise.
	AUTORTFM_DISABLE bool SetPackagePreloadExports(FName VersePackageName, const FVersePathPreloadPathMap& PreloadExports);

	// Stores the unresolved object paths behind the preload exports; digests re-resolve them when cooked
	// Returns `true` if the entry exists, `false` otherwise.
	AUTORTFM_DISABLE bool SetPackagePreloadExportObjectPaths(FName VersePackageName, const FVersePathPreloadObjectPathMap& ObjectPaths);

	// Records the asset paths requested for preload by the compiled verse package (may be empty)
	// Returns `true` if the entry exists, `false` otherwise.
	bool GetPackagePreloadAssetDependencies(FName VersePackageName, TSet<FPrimaryAssetId>& OutPreloadAssetDependencies) const;

	/// Returns `true` if the entry was created, `false` otherwise.
	AUTORTFM_DISABLE bool SetPackagePreloadAssetDependencies(FName VersePackageName, const TSet<FPrimaryAssetId>& PreloadAssetDependencies);

	AUTORTFM_DISABLE bool GetPackageExportedMetadata(const FName VersePackageName, uLang::TArray<uLang::SExportedMetadata>& OutEntries);
	AUTORTFM_DISABLE bool SetPackageExportedMetadata(const FName VersePackageName, const uLang::TArray<uLang::SExportedMetadata>& Entries);
	AUTORTFM_DISABLE uLang::TArray<uLang::SExportedMetadata> GetAllExportedMetadata();
	AUTORTFM_DISABLE int32 ClearAllPackagesExportedMetadata();

#if WITH_VERSE_COMPILER
	// Diagnostics from the package's last compile from source. Returns `false` if the package is unknown.
	AUTORTFM_DISABLE bool GetPackageBuildDiagnostics(FName VersePackageName, TArray<FSolDiagnostic>& OutDiagnostics) const;

	// Pass an empty array to clear a package's cached diagnostics.
	// Returns `false` if the package is unknown, in which case nothing is stored.
	AUTORTFM_DISABLE bool SetPackageBuildDiagnostics(FName VersePackageName, const TArray<FSolDiagnostic>& Diagnostics);

	// Statistics from the package's last compile from source. Returns `false` if the package is unknown.
	AUTORTFM_DISABLE bool GetPackageBuildStatistics(FName VersePackageName, uLang::SBuildStatistics& OutStatistics) const;

	// Pass a default-constructed value to clear. Returns `false` if the package is unknown.
	AUTORTFM_DISABLE bool SetPackageBuildStatistics(FName VersePackageName, const uLang::SBuildStatistics& Statistics);
#endif // WITH_VERSE_COMPILER

	// Records the module-scoped persistent `var`s declared by the compiled verse package (may be empty).
	// Only packages compiled as source declare weak maps; entries for packages that were not rebuilt are
	// retained, so the totals stay complete across incremental builds.
	// Returns `true` if the entry exists, `false` otherwise.
	bool GetPackagePersistentWeakMaps(FName VersePackageName, TArray<FName>& OutWeakMaps, TArray<FName>& OutExternalWriteWeakMaps) const;

	// Returns `true` if the entry already existed, `false` otherwise.
	AUTORTFM_DISABLE bool SetPackagePersistentWeakMaps(FName VersePackageName, const TArray<FName>& WeakMaps, const TArray<FName>& ExternalWriteWeakMaps);


	// Records the redirects produced by the first build to include an external cooked package.
	void AddRedirects(FName VersePackageName, const TArray<FCoreRedirect>& Redirects);

	int32 GetNumGeneratedTypesForPackage(FName VersePackageName) const;
	Verse::EVersePackageCompiled IsCompiled(FName VersePackageName) const;
	AUTORTFM_DISABLE void ReleasePackage(FName VersePackageName);

	// DigestNotes are generated alongside an asset manifest, stored here, and retrieved to be prepended to the generated asset digest.
	AUTORTFM_DISABLE void AddDigestNotes(FName VersePackageName, const uLang::CUTF8String& DigestNotes, const EVerseDigestVariant Variant);
	const uLang::CUTF8String* GetDigestNotes(FName VersePackageName, const EVerseDigestVariant Variant) const;
	void ResetDigests(FName VersePackageName);

	// VHR currently relies on full (non-digest) asset manifests being saved in cooked packages, rather than regenerating them itself.
	// (This is a workaround for the server losing track of asset name casing. If that can be preserved, the server could regenerate the manifest.)
	// They are generated for uncooked packages, stored here, and retrieved to be saved in the generated UVerseDigest.
	// They are then loaded from cooked packages, stored here, and retrieved by VHR builds.
	void AddManifest(FName VersePackageName, const uLang::CUTF8String& Manifest, const TSet<uLang::CUTF8String>& InDependencyPackages, const TSet<FSoftObjectPath>& InClassImports);
	// Copies the manifest out of a cooked digest without retaining the digest or its package.
	void CacheManifestFromDigest(FName VersePackageName, const UVerseDigest* Digest);
	const uLang::CUTF8String* GetManifest(FName VersePackageName, TSet<uLang::CUTF8String>* Dependencies, TSet<FSoftObjectPath>* ClassImports);
	void ResetManifest(FName VersePackageName);

#if WITH_VERSE_COMPILER
	void AllowCookedEpicInternalDigestForPackage(FName VersePackageName);
	UVerseDigest* FindDigestObject(FName VersePackageName, EVerseDigestVariant Variant) const;
#endif // WITH_VERSE_COMPILER
	void GatherAllGeneratedTypesForPackage(FName VersePackageName, TArray<UObject*>& OutGeneratedTypes) const;
#if WITH_EDITORONLY_DATA
	bool HasRedirects(FName VersePackageName) const;
#if WITH_VERSE_BPVM
	AUTORTFM_DISABLE void GatherAllModuleScopedInstances(TArray<FModuleScopedInstance>& OutInstances, UClass* SubTypeOf = nullptr, FName VersePackageNameToFilterBy = NAME_None) const;
	AUTORTFM_DISABLE void GatherAllEditableClasses(TArray<UVerseClass*>& OutClasses, UClass* SubTypeOf = nullptr, FName VersePackageNameToFilterBy = NAME_None) const;
#endif
#endif

	//~ Begin FGCObject interface
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override;
	//~ End FGCObject interface

private:

	struct AUTORTFM_DISABLE FCompiledPackage
	{
		FCompiledPackage();
		~FCompiledPackage();

		void Register(UObject* Object);
		void ReleaseGeneratedTypes(FName VersePackageName);
#if WITH_EDITORONLY_DATA && WITH_VERSE_BPVM
		void GatherAllModuleScopedInstances(TArray<FModuleScopedInstance>& OutInstances, UClass* SubTypeOf = nullptr) const;
		void GatherAllEditableClasses(TArray<UVerseClass*>& OutClasses, UClass* SubTypeOf = nullptr) const;
#endif

		bool bWasLoaded = false;

		// Generated types have been committed, even if the result contains no types.
		bool bTypesCommitted = false;

		TArray<TObjectPtr<UObject>> RetainedObjects;

		// Map of all verse paths which depend on a set of assets
		FVersePathAssetPathMap AssetExports;

		// Per-definition DIRECT deps (direct assets + definition edges).
		FVersePathDepsMap AssetGraph;

		// List of assets the package depended on when last compiled
		TArray<FName> AssetDependencies;

		// Map of all verse paths and assets provided for preload
		FVersePathPreloadPathMap PreloadExports;

		// Object paths behind PreloadExports from the last compile, resolved again when the digest is cooked
		FVersePathPreloadObjectPathMap PreloadExportObjectPaths;

		// List of preloads the package depended on when last compiled
		TSet<FPrimaryAssetId> PreloadAssetDependencies;

		TArray<FCoreRedirect> Redirects;

		// We also cache the per-package dependencies here because we don't want to have to look these up and at the
		// time of the build itself, these are up-to-date.
		TArray<FName> PackageDependencies;

		/// Records package usages that reference any definitions with the `@export_metadata` attribute.
		uLang::TArray<uLang::SExportedMetadata> PackageExportedMetadataMap;

		// Optional Verse source code for the digest representing this package
		TObjectPtr<UVerseDigest> Digests[2] = {nullptr, nullptr};
		uLang::CUTF8String DigestNotes[2];

		// Fingerprint of the package when built with SBuildParams::_bGenerateDigests=true
		uLang::FSolFingerprint DigestGenerationFingerprint;
		// Fingerprint of the package when code is generated and linked (SBuildParams::_bGenerateCode=true and SBuildParams::_bGenerateDigests=true)
		uLang::FSolFingerprint CodeGenerationFingerprint;

#if WITH_VERSE_COMPILER
		/// Diagnostics emitted the last time this package was compiled from source, replayed while
		/// incremental builds skip it.
		TArray<FSolDiagnostic> BuildDiagnostics;

		/// Statistics this package contributed at its last compile from source, replayed by a build that
		/// compiles nothing.
		uLang::SBuildStatistics BuildStatistics;
#endif // WITH_VERSE_COMPILER

		// Module-scoped persistent `var`s declared by this package, by full Verse path.
		// The externally writable ones are recorded in both arrays.
		TArray<FName> PersistentWeakMaps;
		TArray<FName> PersistentExternalWriteWeakMaps;
	};

	AUTORTFM_DISABLE void Register(FName VersePackageName, FCompiledPackage& CompiledPackage, UObject* GeneratedType);

	// FAssetsPackage encapsulates the data generated from the asset reflection process of a package. This data is stored also in UVerseDigest on cook
	struct FAssetsPackage
	{
		void SetFromDigest(const UVerseDigest* Digest);
		uLang::CUTF8String Manifest;
		TSet<uLang::CUTF8String> DependencyPackages;
		TSet<FSoftObjectPath> ClassImports;
	};

	// All known packages, indexed by AST package name
	TMap<FName, FCompiledPackage> Packages;
	// All known asset packages, indexed by AST package name
	TMap<FName, FAssetsPackage> AssetsPackages;
};
