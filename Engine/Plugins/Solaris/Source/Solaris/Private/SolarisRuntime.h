// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "ISolarisRuntime.h"
#include "Misc/Optional.h"
#include "Misc/PackagePath.h"
#include "UObject/GCObject.h"
#include "SolarisDebugDatabase.h"

#include "UObject/ObjectMacros.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include "uLang/Common/Containers/Array.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/CompilerPasses/CompilerTypes.h"

#if WITH_VERSE_COMPILER
#include "VerseUObjectGenerator.h"
#include "uLang/SourceProject/SourceDataProject.h"
#endif

class UPackage;
class UVerseClass;
class UVerseDebugData;
class UVerseDigest;
class ISolarisDebuggee;
struct FCompiledPackageRegistry;
class FSolarisDebuggee;
class FSolarisDebugDatabase;
enum class EVerseDigestVariant : uint8;
struct FCoreRedirect;

namespace Verse
{
struct FDiagnostic;
#if WITH_VERSE_VM
struct FNativeFrame;
struct FRunningContext;
#endif
}
using FSolDiagnostic = Verse::FDiagnostic;

namespace uLang { class CSourcePackage; class CSourceProject; }

#if WITH_EDITORONLY_DATA
namespace UE::Private { struct IClassReinstancer; }
#endif // WITH_EDITORONLY_DATA

class FSolarisRuntime : public ISolarisRuntime, public TSharedFromThis<FSolarisRuntime>
{
public:
	AUTORTFM_DISABLE FSolarisRuntime();
	AUTORTFM_DISABLE virtual ~FSolarisRuntime();

	//~ Begin ISolarisRuntime interface
	virtual UPackage* CreateUClassPackage(const TCHAR* UClassPackagePath) override;
	virtual void AddCompiledUPackage(UPackage* Package) override;
	virtual bool IsFullyLinked() const override;
#if WITH_VERSE_COMPILER
	virtual bool TryLink(TArray<FSolDiagnostic>& OutDiagnostics, bool bRequireCompleteLink) override;
	virtual void GetLinkStatus(TArray<FSolDiagnostic>& OutDiagnostics) override;
	virtual bool ForceLinking(TArray<FSolDiagnostic>& OutDiagnostics) override;
	virtual void DeleteAllLinkTasks() override;
	virtual void GatherAllGeneratedTypesForPackage(FName VersePackageName, TArray<UObject*>& OutGeneratedTypes) const override;
	virtual TOptional<FVersionedDigestCode> GetDigestCodeForPackage(FName VersePackageName) const override;
	virtual TOptional<FVersionedDigestCode> GetPublicAndEpicInternalDigestCodeForPackage(FName VersePackageName) const override;
	virtual UObject* GetDebugDataForPackage(FName VersePackageName) const override;
#if WITH_EDITORONLY_DATA
	virtual void AddActiveDeadClass(UVerseClass* MissingClass) override;
	virtual void ClearActiveDeadClasses() override;
	UVerseClass* FindActiveDeadClass(const FString& PathName);

	void UpdateEditorClassReferences(const TMap<UClass*, UClass*>& OldClassToNewClass);
#endif // WITH_EDITORONLY_DATA
#endif // WITH_VERSE_COMPILER

	virtual UObject* GetInstantiationOuter() const override;
	virtual EObjectFlags GetInstantiationFlags() const override;
	AUTORTFM_DISABLE virtual void ReleasePackage(FName VersePackageName) override;
	void SetGeneratedTypes(FName VersePackageName, const TArray<TObjectPtr<UObject>>& Types, const TArray<FCoreRedirect>& Redirects);
#if WITH_EDITORONLY_DATA
	void AddRedirects(FName VersePackageName, const TArray<FCoreRedirect>& Redirects);
	bool HasRedirects(FName VersePackageName);
#if WITH_VERSE_BPVM
	AUTORTFM_DISABLE virtual void GatherAllModuleScopedInstances(TArray<FModuleScopedInstance>& OutInstances, UClass* SubTypeOf, FName VersePackageNameToFilterBy) const override;
	AUTORTFM_DISABLE virtual void GatherAllEditableClasses(TArray<UVerseClass*>& OutClasses, UClass* SubTypeOf, FName VersePackageNameToFilterBy) const override;
#endif  // WITH_VERSE_BPVM
#endif // WITH_EDITORONLY_DATA
	virtual void EnqueueReinstancingTask(UClass* OldClass, UVerseClass* NewClass) override;
	virtual void ProcessReinstancingQueue() override;

	virtual bool GetAssetPackageExports(const FName VersePackageName, FVersePathAssetPathMap& OutAssetExports) override;
	virtual bool SetAssetPackageExports(const FName VersePackageName, const FVersePathAssetPathMap& AssetExports) override;
	virtual bool GetPackageAssetDependencies(const FName VersePackageName, TArray<FName>& OutAssetDependencies) override;
	virtual bool SetPackageAssetDependencies(const FName VersePackageName, const TArray<FName>& UsedAssets) override;
	virtual bool SetAssetGraph(const FName VersePackageName, const FVersePathDepsMap& AssetGraph) override;
	virtual bool GetVersePathDirectDependencies(const FName VersePackageName, const uLang::CUTF8String& VerseScopePath, TSet<FName>& OutDirectAssets, TArray<TPair<FName, uLang::CUTF8String>>& OutDefinitionEdges) override;
	virtual bool GetVersePathAssetDependencies(const FName VersePackageName, const uLang::CUTF8String& VerseScopePath, int32 MaxDepth, TSet<FName>& OutAssetPackages) override;
	virtual bool GetVersePathsReferencingAsset(const FName AssetPackageName, int32 MaxDepth, TArray<TPair<FName, uLang::CUTF8String>>& OutVersePaths) override;
	virtual void GetAllCompiledPackageNames(TArray<FName>& OutPackageNames) override;
	virtual bool GetVerseClassAssetDependencies(const UClass* VerseClass, int32 MaxDepth, TSet<FName>& OutAssetPackages) override;
	virtual bool GetPackagePluginDependencies(const FName VersePackageName, TArray<FName>& OutPluginDependencies) override;
	virtual bool SetPackagePluginDependencies(const FName VersePackageName, const TArray<FName>& PluginDependencies) override;
	virtual bool GetPackagePreloadExports(const FName VersePackageName, FVersePathPreloadPathMap& OutAssetExports) override;
	virtual bool SetPackagePreloadExports(const FName VersePackageName, const FVersePathPreloadPathMap& AssetExports) override;
	virtual bool SetPackagePreloadExportObjectPaths(const FName VersePackageName, const FVersePathPreloadObjectPathMap& ObjectPaths) override;
	virtual bool GetPackagePreloadDependencies(const FName VersePackageName, TSet<FPrimaryAssetId>& OutPreloadDependencies) override;
	virtual bool SetPackagePreloadDependencies(const FName VersePackageName, const TSet<FPrimaryAssetId>& PreloadDependencies) override;

	virtual bool GetPackageExportedMetadata(const FName VersePackageName, uLang::TArray<uLang::SExportedMetadata>& OutEntries) override;
	virtual bool SetPackageExportedMetadata(const FName VersePackageName, const uLang::TArray<uLang::SExportedMetadata>& Entries) override;
	virtual uLang::TArray<uLang::SExportedMetadata> GetAllExportedMetadata() override;
	virtual int32 ClearAllPackagesExportedMetadata() override;
#if WITH_VERSE_COMPILER
	virtual bool GetPackageBuildDiagnostics(const FName VersePackageName, TArray<FSolDiagnostic>& OutDiagnostics) override;
	virtual bool SetPackageBuildDiagnostics(const FName VersePackageName, const TArray<FSolDiagnostic>& Diagnostics) override;
	virtual bool GetPackageBuildStatistics(const FName VersePackageName, uLang::SBuildStatistics& OutStatistics) override;
	virtual bool SetPackageBuildStatistics(const FName VersePackageName, const uLang::SBuildStatistics& Statistics) override;
#endif // WITH_VERSE_COMPILER

	virtual bool GetPackagePersistentWeakMaps(const FName VersePackageName, TArray<FName>& OutWeakMaps, TArray<FName>& OutExternalWriteWeakMaps) override;
	virtual bool SetPackagePersistentWeakMaps(const FName VersePackageName, const TArray<FName>& WeakMaps, const TArray<FName>& ExternalWriteWeakMaps) override;
	//~ End ISolarisRuntime interface

	static UPackage* FindOrCreateMetadataPackage(const TCHAR* VersePackageName, const TCHAR* MetadataName);

	void AddEmptyPackage(FName VersePackageName);
	void AddDigest(FName VersePackageName, const uLang::CUTF8String& DigestCode, const TCHAR* PackageProjectName, EVerseDigestVariant Variant, uint32 VerseVersion, const TArray<FName>& DigestDependencyPackageNames);
	void AddDigestNotes(FName VersePackageName, const uLang::CUTF8String& DigestNotes, const EVerseDigestVariant Variant);
	void AddManifest(FName VersePackageName, const uLang::CUTF8String& Manifest, const TSet<uLang::CUTF8String>& InDependencyPackages, const TSet<FSoftObjectPath>& InClassImports);
	void ResetDigests(FName VersePackageName);
	void ResetManifest(FName VersePackageName);
	const uLang::CUTF8String* GetDigestNotes(FName VersePackageName, const EVerseDigestVariant Variant) const;
	const uLang::CUTF8String* GetManifest(FName VersePackageName, TSet<uLang::CUTF8String>* Dependencies, TSet<FSoftObjectPath>* ClassImports);
	const uLang::FSolFingerprint& GetLastBuildFingerprint(FName VersePackageName, const uLang::SBuildParams& BuildParams);
	void SetLastBuildFingerprint(FName VersePackageName, const uLang::FSolFingerprint& Fingerprint, const uLang::SBuildParams& BuildParams);

	// Removes all compiled packages from the CompiledPackageRegistry
	void ReleaseAllCompiledPackages();

#if WITH_VERSE_COMPILER
	TOptional<FVersionedDigestCode> GetDigestCodeForPackage(FName VersePackageName, EVerseDigestVariant Variant) const;
	void AllowCookedEpicInternalDigestForPackage(FName VersePackageName);

	/*
	* Searches Asset Registry for Verse digests and generated types and adds their UPackages to CookedVersePackagesForHotReload
	*/
	virtual void GatherCookedVersePackagesForHotReload(TSet<FName>* InExcludeVersePackages = nullptr) override;

	/*
	* Loads the UPackages in CookedVersePackagesForHotReload and registers each one with the compiled package registry,
	* skipping any whose Verse package is already compiled
	*/
	AUTORTFM_DISABLE virtual void LoadCookedVersePackagesForHotReload() override;
#endif // WITH_VERSE_COMPILER

	virtual Verse::EVersePackageCompiled IsCompiled(FName VersePackageName) const override;
	int32 GetNumGeneratedTypesForPackage(FName VersePackageName) const;
#if WITH_VERSE_COMPILER && WITH_VERSE_BPVM
	void SetObjectGenerator(TSharedRef<Verse::FUObjectGenerator> Generator, TArray<FSolDiagnostic>& OutDiagnostics);
#endif // WITH_VERSE_COMPILER && WITH_VERSE_BPVM
	void SetProgramRevision(const uint32_t InProgramRevision);
	uint32_t GetProgramRevision() const { return ProgramRevision; }

	AUTORTFM_DISABLE void AllowDebugging(bool bAllow);
	AUTORTFM_DISABLE virtual void DebugDataLoaded(FName VersePackageName, UVerseDebugData* DebugData) override;
	AUTORTFM_DISABLE virtual void CacheManifestFromDigest(FName VersePackageName, const UVerseDigest* Digest) override;
#if WITH_VERSE_COMPILER
	AUTORTFM_DISABLE virtual void ResetDebugDatabase() override;
	virtual bool HasDebugDatabase() const;
#endif // WITH_VERSE_COMPILER
	void ReleaseDebugData(FName VersePackageName);
	bool IsDebuggingAllowed() const;
	AUTORTFM_DISABLE TSharedPtr<ISolarisDebuggee> GetDebuggee();
	TSharedPtr<FSolarisDebugDatabase> GetDebugDatabase();
	AUTORTFM_DISABLE TSharedRef<FSolarisDebugDatabase> GetOrCreateDebugDatabase();
	bool GetDebugCallstack(
		FSolarisAddDiagnosticEntry&& AddDiagnosticEntry,
		FSolarisMapPathToClient&& MapPathToClient,
		Verse::EDebugCallstackOptions Options,
		const FFrame* StackFrame);
#if WITH_EDITORONLY_DATA
	AUTORTFM_DISABLE void StoreIdentities(const uLang::TSRef<uLang::CSemanticProgram>& SemanticResult);
#endif

private:
#if WITH_VERSE_VM
	bool GetVVMDebugCallstack(
		Verse::FRunningContext RunningContext,
		const Verse::FNativeFrame& TopNativeFrame,
		Verse::EDebugCallstackOptions Options,
		FSolarisAddDiagnosticEntry&& AddDiagnosticEntry);
#endif
	UPackage* CreateNewUClassPackage(const TCHAR* UClassPackagePath);
	AUTORTFM_DISABLE void OnContentPathDismounted(const FString& RootPath, const FString& RelativeContentPath);

	AUTORTFM_DISABLE void EnsureCompiledPackageRegistryExists();

	// Wrapped in a TUniquePtr<> so that we defer FGCObject instantiation -- if 
	// instantiated too early, before the UObject system is ready, it'll blow up
	TUniquePtr<FCompiledPackageRegistry> CompiledPackageRegistry;
	
#if WITH_VERSE_COMPILER && WITH_VERSE_BPVM
	mutable TSharedPtr<Verse::FUObjectGenerator> UObjectGenerator;
	bool bIsLinking = false;
#endif

	uint32_t ProgramRevision = 0;
	static TCHAR const* const VerseSubPath;
	static TCHAR const* const VniSubPath;

	// Old class to New class
	TMap<UClass*, UClass*> ReinstancingQueue;
#if WITH_EDITORONLY_DATA
	TUniquePtr<UE::Private::IClassReinstancer> Reinstancer;
#endif//WITH_EDITORONLY_DATA

	// Digests
	static TCHAR const* const DigestName;
	static TCHAR const* const EpicInternalDigestName;
	static TCHAR const* GetVariantDigestName(EVerseDigestVariant Variant);

	// Debugging support
	static TCHAR const* const DebugDataName;
	TSharedPtr<FSolarisDebugDatabase> DebugDatabase;
	TSharedPtr<FSolarisDebuggee> Debuggee;

	// Debug data add/remove listeners
	FDelegateHandle OnContentPathDismountedHandle;

#if WITH_VERSE_COMPILER

	/**
	* Names of UPackages holding the digests and generated types the compiler needs kept alive
	*/
	TSet<FName> CookedVersePackagesForHotReload;

#if WITH_EDITORONLY_DATA
	TMap<FString, TWeakObjectPtr<UVerseClass>> ActiveDeadClasses;
#endif // WITH_EDITORONLY_DATA
#endif // WITH_VERSE_COMPILER

	friend struct FCompiledPackageRegistry;
};
