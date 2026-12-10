// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Assets/VerseAssetReflectionDDC.h"
#include "Assets/VersePropertyReflection.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "IO/IoHash.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"

#if WITH_VERSE_COMPILER

struct FAssetData;

/**
 * Cache of what an asset reflector produces from a loaded asset, kept in the DDC, so asset reflection doesn't load unchanged
 * assets. Inputs from the asset and its hard dependencies go into the key. Inputs from the rest of the module can't, so they
 * are stored with the entry and checked before it is used, and the module lookups the reflector made are replayed.
 */
namespace verse::IPropertyReflection::OutputCache
{
	struct FDeclLookup
	{
		uint8 AccessLevel = 0;
		uint8 Kind = 0;
		FString ObjectPath;
		FString ReferencingPath;
		uLang::CUTF8String Result;
	};

	struct FRedirectLookup
	{
		FString ObjectPath;
		FString ResolvedPath;
	};

	/** Its type path starts with the owning plugin's Verse path, which the key doesn't cover. */
	struct FTypeReferenceLookup
	{
		FString AssetPath;
		FString TypePath;
		FString TypePackage;
	};

	/** A Verse class or struct found by path to name a field's type, and the names it had: empty when it wasn't loaded. */
	struct FVerseTypeLookup
	{
		FString TypePath;
		FString Names;
	};

	struct FExternalParentLookup
	{
		FString PackageName;
		bool bResult = false;
	};

	/**
	 * What a reflector's GetParentAsset returned, and the module lookups it made. GetParentAsset is asked before the module
	 * has its external parents, so these are checked on their own.
	 */
	struct FParentAsset
	{
		FString ObjectPath;
		TArray<FDeclLookup> DeclLookups;
		TArray<FRedirectLookup> RedirectLookups;
		TArray<FExternalParentLookup> ExternalParentLookups;
		TArray<FTypeReferenceLookup> TypeReferenceLookups;
	};

	/** What a reflector's fragment wrote, replayed in place of running it. */
	struct FCachedOutput
	{
		EReflectionResult Result = EReflectionResult::Properties;

		uLang::CUTF8String ManifestText;
		uLang::CUTF8String DigestNotes;
		uLang::CUTF8String RedirectorsText;
		TSet<uLang::CUTF8String> FragmentUsingPaths;
		TSet<uLang::CUTF8String> FragmentDependencyPackages;
		TArray<FString> FragmentClassImports;

		TOptional<FParentAsset> ParentAsset;

		/** Checked before the entry is used: inputs that aren't in the key. */
		uint64 FragmentInputHash = 0;
		uint8 AssetAccessLevel = 0;
		bool bHasRootModule = false;
		bool bCanHackPublicAccess = false;
		TArray<FDeclLookup> DeclLookups;
		TArray<FRedirectLookup> RedirectLookups;
		TArray<FExternalParentLookup> ExternalParentLookups;
		TArray<FTypeReferenceLookup> TypeReferenceLookups;
		TArray<FVerseTypeLookup> VerseTypeLookups;
	};

	using FKey = FIoHash;

	/** The asset registry data MakeKey reads for dependency closures; share one across a batch of keys. */
	struct FDependencyClosureCache
	{
		struct FPackage
		{
			/** Empty for script packages, which closures include but don't follow. */
			TArray<FName> Dependencies;

			FIoHash KeyHash;

			bool bIsScriptPackage = false;

			/** Loaded with changes the registry's saved hash doesn't have, or no saved hash or dependency data for a package that isn't a script package. */
			bool bBlocksKey = false;
		};

		TMap<FName, FPackage> Packages;

		/** Saved hashes of the controller's global dependencies, which every key includes. */
		FIoHash GlobalDependenciesHash;
		/** A global dependency is loaded with changes the registry's saved hash doesn't have. */
		bool bGlobalDependenciesBlockKeys = false;
	};

	/**
	 * Key for an asset's cached output, from the reflector's version and config, the FN version and the asset's saved hash.
	 * With DependencyClosure, also the saved hashes of its hard dependency closure and the engine changelist. Unset when a
	 * package that goes into the key has no saved hash or dependency data, or is loaded with changes the registry's saved
	 * hash doesn't have (edited, or saved before the registry rescanned it), or, with DependencyClosure, when the build has
	 * no engine changelist; the asset is then reflected uncached.
	 */
	TOptional<FKey> MakeKey(const FGuid& ReflectorVersion, uint32 ReflectionConfigHash, uint32 VerseUploadedAtFNVersion, const FAssetData& AssetData, FDependencyClosureCache* DependencyClosure = nullptr);

	uint64 HashReservedWords(const uLang::TSet<uLang::CUTF8String>& ReservedWords);

	/** The inputs of InstancedReflection's class fragment that FInstancedAssetReflectionInput doesn't hold. */
	uint64 HashClassInput(const uLang::CUTF8String& ThisType, const uLang::CUTF8String& ThisModulePath, TConstArrayView<FPropertyConversion> Conversions);

	/** While alive, module lookups made on this thread through the Record functions are added to Target. */
	class FScopedLookupRecording
	{
	public:
		explicit FScopedLookupRecording(FCachedOutput& Target);
		~FScopedLookupRecording();

		FScopedLookupRecording(const FScopedLookupRecording&) = delete;
		FScopedLookupRecording& operator=(const FScopedLookupRecording&) = delete;

	private:
		FCachedOutput* Previous;
	};

	/** The Record functions add a module lookup and its result to the recording active on this thread, if any. */
	void RecordDeclLookup(Verse::AssetReflection::EAccessLevel AccessLevel, Verse::AssetReflection::EAssetDeclKind Kind, const FString& ObjectPath, const FString& ReferencingPath, const uLang::CUTF8String& Result);

	void RecordRedirect(const FString& ObjectPath, const FString& ResolvedPath);

	void RecordTypeReference(const FTopLevelAssetPath& AssetPath, const FVerseTypeReference& Result);

	void RecordExternalParentLookup(FName PackageName, bool bResult);

	/** For the types an interop container names its fields with (UVerseAssetReflectionInteropData::GetReferencedVerseTypes). */
	void RecordVerseTypeLookups(TConstArrayView<FTopLevelAssetPath> TypePaths);

	void CaptureContext(FCachedOutput& Cached, const Verse::AssetReflection::FRootModule* RootModule, Verse::AssetReflection::EAccessLevel AssetAccessLevel);

	/** Replays the recorded lookups against the module. */
	bool IsContextValid(const FCachedOutput& Cached, const Verse::AssetReflection::FRootModule* RootModule, Verse::AssetReflection::EAccessLevel AssetAccessLevel);

	/** Called at module startup and shutdown: the controllers only hold entries inside a Solaris reflection pass. */
	void StartTrackingReflectionPasses();
	void StopTrackingReflectionPasses();

	/**
	 * Drives the cache for one reflector: call BeginAssetQuery from its query, and run its fragment through ReflectFragment.
	 * The first query under a mount point fetches the entries of every asset of AssetClass there in one DDC request. A hit
	 * skips the preload and is replayed once its module lookups check out; a miss reflects while recording, then stores.
	 * Game thread only.
	 */
	class FReflectionCacheController
	{
	public:
		/**
		 * InKind names the reflector in the DDC keys. Every asset of InGlobalDependencyClasses goes into every key, for assets
		 * the reflected ones link on load without saving a reference to them. InGetAssetKeyState returns process or object state
		 * that goes into the asset's key, or no value to reflect it uncached. An asset whose state has changed by the time it is
		 * reflected is reflected uncached and not stored.
		 */
		FReflectionCacheController(const FGuid& InVersion, const FTopLevelAssetPath& InAssetClass, bool bInRecursiveClasses, const bool& bInEnabled, const TCHAR* InName, const TCHAR* InKind,
			TArray<FTopLevelAssetPath> InGlobalDependencyClasses = {}, TFunction<TOptional<uint32>(const FAssetData&)> InGetAssetKeyState = {});
		~FReflectionCacheController();

		FReflectionCacheController(const FReflectionCacheController&) = delete;
		FReflectionCacheController& operator=(const FReflectionCacheController&) = delete;

		/** Call once per asset from the reflector's query. Returns whether to preload it: false if its entry is stored. */
		bool BeginAssetQuery(const Verse::AssetReflection::FInstancedAssetQueryInput& Input, uint32 ReflectionConfigHash, bool bDefaultPreload);
		/**
		 * Runs Uncached, which writes to the output it is given, or replays what it wrote. ExtraInputHash covers inputs of the
		 * fragment that Input doesn't hold.
		 */
		void ReflectFragment(const Verse::AssetReflection::FInstancedAssetReflectionInput& Input, Verse::AssetReflection::FInstancedAssetReflectionOutput& Output,
			TFunctionRef<EReflectionResult(Verse::AssetReflection::FInstancedAssetReflectionOutput&)> Uncached, uint64 ExtraInputHash = 0);

		/**
		 * For reflectors whose fragment reads the asset's properties in a step of its own: a result that can't be cached keeps
		 * the fragment that ran it from being stored. Returns true when there are properties to declare.
		 */
		bool GetVersePropertiesFromObjectProperties(const FPropertyGeneratorInput& Input, TFunctionRef<EReflectionResult()> Uncached);

		/**
		 * For reflectors that override GetParentAsset; a hit answers without loading the asset. The answer may depend on the
		 * module only through recorded lookups and whether it can hack public access.
		 */
		FSoftObjectPath GetParentAsset(const FAssetData& AssetData, const Verse::AssetReflection::FRootModule& RootModule, TFunctionRef<FSoftObjectPath()> Uncached);

		/** Drops every controller's entries when a reflection pass ends. */
		static void OnPassEnd();

	private:
		struct FEntry
		{
			FKey Key;
			TOptional<uint32> KeyState;
			// The key inputs IsKeyCurrent can't read from the asset registry again.
			uint32 KeyConfigHash = 0;
			uint32 VerseUploadedAtFNVersion = 0;

			// Decoded from Batch into Hit on first use.
			bool bStored = false;
			int32 BatchIndex = INDEX_NONE;
			TSharedPtr<AssetReflectionDDC::FPayloadBatch> Batch;
			TOptional<FCachedOutput> Hit;
			bool bHasKey = false;
			/** Set by its first query in the pass; a second query fetches it again. */
			bool bQueried = false;
			TOptional<FParentAsset> ParentAsset;

			// While its fragment runs uncached, and whether what it produces can be stored.
			bool bReflecting = false;
			bool bPendingStorable = true;

			/** The package dirty state generation the key was last made or checked in. */
			uint32 PackageStateGeneration = 0;
		};

		void Prefetch(const Verse::AssetReflection::FInstancedAssetQueryInput& Input, uint32 ReflectionConfigHash);
		/** Null outside a reflection pass, or when the asset has no entry in the current one. */
		FEntry* FindEntry(const FString& ObjectPath);
		FEntry* FindEntry(const FAssetData& AssetData);
		static void ResolveHit(FEntry& Entry);
		/** False if a package in the entry's key has been edited or saved since the key was made. */
		bool IsKeyCurrent(FEntry& Entry, const FAssetData& AssetData);
		void Store(const FEntry& Entry, const FCachedOutput& Output, const FAssetData& AssetData) const;

		FGuid Version;
		FTopLevelAssetPath AssetClass;
		bool bRecursiveClasses;
		const bool& bEnabled;
		FString Name;
		FString Kind;
		TArray<FTopLevelAssetPath> GlobalDependencyClasses;
		TFunction<TOptional<uint32>(const FAssetData&)> GetAssetKeyState;

		// Keyed by object path. Only holds the current reflection pass, EntriesPass.
		TMap<FString, FEntry> Entries;
		uint64 EntriesPass = 0;

		// The registry data IsKeyCurrent reads, valid while no package changes dirty state.
		FDependencyClosureCache RevalidationClosure;
		TOptional<uint32> RevalidationGeneration;

		static TArray<FReflectionCacheController*>& GetControllers();
	};
}

#endif // WITH_VERSE_COMPILER
