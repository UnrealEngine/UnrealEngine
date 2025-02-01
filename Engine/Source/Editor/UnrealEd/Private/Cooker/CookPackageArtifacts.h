// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Cooker/CookDependency.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "DerivedDataBuildDefinition.h"
#include "IO/IoHash.h"
#include "Logging/LogVerbosity.h"
#include "Serialization/PackageWriter.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"

class FCbObject;
class FCbObjectView;
class FCbWriter;
class ITargetPlatform;
class UObject;
class UPackage;
struct FSavePackageResultStruct;
template <typename FuncType> class TUniqueFunction;

namespace UE::Cook { class FPackageArtifacts; }
namespace UE::Cook { struct FBuildDefinitionList; }
namespace UE::Cook { struct FGenerationHelper; }
namespace UE::Cook { struct FIncrementalCookAttachments; }

bool LoadFromCompactBinary(FCbObjectView ObjectView, UE::Cook::FPackageArtifacts& CookAttachments);
FCbWriter& operator<<(FCbWriter& Writer, const UE::Cook::FPackageArtifacts& CookAttachments);
bool LoadFromCompactBinary(FCbObject&& Object, UE::Cook::FBuildDefinitionList& Definitions);
FCbWriter& operator<<(FCbWriter& Writer, const UE::Cook::FBuildDefinitionList& Definitions);

namespace UE::Cook
{

/**
 * Non-runtime data recorded about each package and stored in the cook Oplog as attachments to the package.
 * Includes BuildResults built from the package that can be used for future incremental cooks, and the dependencies
 * discovered for those BuildResults while the package was loading and cook-saving.
 *
 * Notes about the dependencies:
 * All dependencies except for those marked Runtime contribute to the BuildResult's TargetDomain Key. If HasKeyMatch
 * returns false after fetching this structure for a package at the beginning of cook, then the package is not
 * iteratively skippable and needs to be recooked, and this structure needs to be recalculated for the package.
 *
 * Runtime fields on the dependencies are used to inform the cook of discovered softreferences that need to be added to
 * the cook when the package is cooked.
 */
class FPackageArtifacts
{
public:
	FPackageArtifacts();
	~FPackageArtifacts();
	FPackageArtifacts(const FPackageArtifacts&);
	FPackageArtifacts(FPackageArtifacts&&);
	FPackageArtifacts& operator=(const FPackageArtifacts&);
	FPackageArtifacts& operator=(FPackageArtifacts&&);

	
	const TArray<FCookDependency>& GetBuildDependencies() const;
	/** Get all of the runtime dependencies reported by the package, both script and content. */
	const TArray<FName>& GetRuntimeDependencies() const;
	/** Return runtime dependencies reported by the package that are content packages; script packages are removed. */
	template <typename AllocatorType>
	void GetRuntimeContentDependencies(TArray<FName, AllocatorType>& OutDependencies) const;
	/** Helper function to filter GetBuildDependencies for the transitive build dependencies. */
	template <typename AllocatorType>
	void GetTransitiveBuildDependencies(TArray<FName, AllocatorType>& OutDependencies) const;

	// Data about the Key and Package that are not dependencies
	/**
	 * True if the structure has been calculated or fetched and accurately reports dependencies and
	 * key for the package. False if the stucture is default, has been reset, or was marked invalid.
	 */
	bool IsValid() const;
	bool HasSaveResults() const;
	FName GetPackageName() const;
	const FIoHash& GetStoredKey() const;
	const FIoHash& GetCurrentKey() const;
	bool HasKeyMatch(FGenerationHelper* GenerationHelper);

	// Modifying the structure data
	enum class ECurrentKeyResult
	{
		Success,
		Invalidated,
		Error,
	};
	/**
	 * Calculate the current key(s) from the BuildDependencies stored on this PackageArtifacts, and store it in
	 * GetCurrentKey().
	 * 
	 * @param GenerationHelper - If non-null, provides the lookup for the AssetPackageData of generated packages.
	 *                           Must be provided if any generated packages are in the dependencies.
	 */
	ECurrentKeyResult TryCalculateCurrentKey(FGenerationHelper* GenerationHelper,
		TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages = nullptr);
	void Reset();
	void Empty();

	// Construction functions
	/**
	 * Read dependencies for the given targetplatform of the given package out of global dependency trackers
	 * that have recorded its data during the package's load/other/save operations in the current cook session.
	 * 
	 * @param GenerationHelper - If non-null, provides the lookup for the AssetPackageData of generated packages.
	 *                           Must be provided if any generated packages are in the dependencies.
	 */
	static FPackageArtifacts Collect(UPackage* Package, const ITargetPlatform* TargetPlatform,
		FSavePackageResultStruct* SaveResult, FGenerationHelper* GenerationHelper, bool bGenerated,
		TArray<FName>&& RuntimeDependencies, TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages = nullptr);
	static FPackageArtifacts CollectSettingsObject(const UObject* Object,
		TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages);

	// Fetch function to load the dependencies from a PackageStore is not yet implemented independently for
	// this structure. Use FIncrementalCookAttachments instead.

private:
	TArray<UE::Cook::FCookDependency> BuildDependencies;
	TArray<FName> RuntimeDependencies;
	FName PackageName;
	FIoHash StoredKey;
	FIoHash CurrentKey;
	bool bHasSaveResults = false;
	bool bValid = false;

	friend bool ::LoadFromCompactBinary(FCbObjectView ObjectView, FPackageArtifacts& CookAttachments);
	friend FCbWriter& ::operator<<(FCbWriter& Writer, const FPackageArtifacts& CookAttachments);
	friend FIncrementalCookAttachments;
};

/**
 * Non-persistent cache of groups of cookdependencies. Dependencies to a CookDependencyGroup are not persistently
 * recorded into the oplog, instead we make a copy of all of their dependencies and append those dependencies onto
 * the CookDependencies that are written for a package.
 *
 * Example: The cookdependencies used by the CDO of a settings object that itself is configured by config values.
 *          The settings object's class's schema and the list of config settings are included in the cookdependencies.
 */
class FCookDependencyGroups
{
public:
	struct FRecordedDependencies
	{
		FPackageArtifacts Artifacts;
		TArray<TPair<ELogVerbosity::Type, FString>> Messages;
		bool bInitialized = false;
	};

	static FCookDependencyGroups& Get();
	FRecordedDependencies& FindOrCreate(UPTRINT Key);

private:
	TMap<UPTRINT, FRecordedDependencies> Groups;
};

/** Wrapper around TArray<FBuildDefinition>, used to provide custom functions for compactbinary, collection, and fetch */
struct FBuildDefinitionList
{
public:
	TArray<UE::DerivedData::FBuildDefinition> Definitions;

	void Reset();
	void Empty();

	/** Collect DDC BuildDefinitions that were issued from the load/save of the given package and platform. */
	static FBuildDefinitionList Collect(UPackage* Package, const ITargetPlatform* TargetPlatform,
		TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages = nullptr);

private:
	friend bool ::LoadFromCompactBinary(FCbObject&& ObjectView, FBuildDefinitionList& Definitions);
	friend FCbWriter& ::operator<<(FCbWriter& Writer, const FBuildDefinitionList& Definitions);
};

/** All of the metadata that is written/read to the oplog for the incremental cook of a package. */
struct FIncrementalCookAttachments
{
	FPackageArtifacts Artifacts;
	FBuildDefinitionList BuildDefinitions;
	IPackageWriter::ECommitStatus CommitStatus = IPackageWriter::ECommitStatus::NotCommitted;

	void Reset();
	void Empty();
	void AppendCommitAttachments(TArray<IPackageWriter::FCommitAttachmentInfo>& OutAttachments);

	static void Fetch(TArrayView<FName> PackageNames, const ITargetPlatform* TargetPlatform,
		ICookedPackageWriter* PackageWriter,
		TUniqueFunction<void(FName PackageName, FIncrementalCookAttachments&& Result)>&& Callback);
	static FIncrementalCookAttachments Collect(UPackage* Package,
		const ITargetPlatform* TargetPlatform, FSavePackageResultStruct* SaveResult,
		FGenerationHelper* GenerationHelper, bool bGenerated, TArray<FName>&& RuntimeDependencies);
};

} // namespace UE::Cook


////////////////////////////////
// Inline Implementations
////////////////////////////////

namespace UE::Cook
{

inline const TArray<FName>& FPackageArtifacts::GetRuntimeDependencies() const
{
	return RuntimeDependencies;
}

template <typename AllocatorType>
inline void FPackageArtifacts::GetRuntimeContentDependencies(TArray<FName, AllocatorType>& OutDependencies) const
{
	OutDependencies.Reserve(OutDependencies.Num() + RuntimeDependencies.Num());
	for (FName RuntimeDependency : RuntimeDependencies)
	{
		if (!FPackageName::IsScriptPackage(WriteToString<256>(RuntimeDependency)))
		{
			OutDependencies.Add(RuntimeDependency);
		}
	}
}

inline const TArray<FCookDependency>& FPackageArtifacts::GetBuildDependencies() const
{
	return BuildDependencies;
}

template <typename AllocatorType>
inline void FPackageArtifacts::GetTransitiveBuildDependencies(TArray<FName, AllocatorType>& OutDependencies) const
{
	for (const FCookDependency& BuildDependency : BuildDependencies)
	{
		if (BuildDependency.GetType() == ECookDependency::TransitiveBuild)
		{
			OutDependencies.Add(BuildDependency.GetPackageName());
		}
	}
}

inline FName FPackageArtifacts::GetPackageName() const
{
	return PackageName;
}

inline const FIoHash& FPackageArtifacts::GetStoredKey() const
{
	return StoredKey;
}

inline const FIoHash& FPackageArtifacts::GetCurrentKey() const
{
	return CurrentKey;
}

} // namespace UE::Cook
