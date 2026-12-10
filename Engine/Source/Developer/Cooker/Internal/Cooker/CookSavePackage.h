// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Cooker/CookImportsChecker.h"
#include "Cooker/CookPackageArtifacts.h"
#include "CoreTypes.h"
#include "Hash/ShaderHash.h"
#include "Misc/Optional.h"
#include "Serialization/PackageWriter.h"
#include "UObject/ArchiveCookContext.h"
#include "UObject/ICookInfo.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Package.h"

class FSavePackageContext;
class ITargetPlatform;
namespace UE::Cook { enum class EReachability : uint8; }
namespace UE::Cook { class FCookDirector; }
namespace UE::Cook { struct FCookPackageSave; }
namespace UE::Cook { struct FCookSavePackageContext; }
namespace UE::Cook { struct FPackageData; }
namespace UE::Cook { struct FTickStackData; }
struct FAssetDependency;
struct FSavePackageResultStruct;

namespace UE::Cook
{

/** Local parameters and helper functions used by SaveCookedPackage */
class FSaveCookedPackageContext
{
public:
	FSaveCookedPackageContext(FCookDirector& InCooker, FPackageData& InPackageData,
		TArrayView<const ITargetPlatform*> InPlatformsForPackage, FTickStackData& StackData,
		EReachability InCommitType);

private:

	// Hooks used by friends
	void SetupPackage();
	void SetupPlatform(const ITargetPlatform* InTargetPlatform, int32 InPlatformIndex);
	void FinishPlatform();
	void FinishPackage();

	// private helper functions
	/**
	 * Performs the save-time initialization of the package's world that UEditorEngine::Save would otherwise perform
	 * and undo around each save, once for all the saves of the platform, so that every save serializes the same
	 * objects. No-op for packages that are not worlds or whose world already has a physics scene.
	 */
	void SetupWorldForPlatform();
	FCookPackageSave GetCookPackageSave();
	void ArtifactsBeginPackageSave();
	void ArtifactsEndPackageSave();
	void ArtifactsValidatePackageSave();
	void ArtifactsCommitPackageSave(bool bSuccessful);
	/** Undoes SetupWorldForPlatform, if it initialized anything. */
	void TeardownWorldForPlatform();
	void CalculateImportsCheckerData();
	void CalculatePlatformAgnosticRuntimeDependencies();
	void CalculatePlatformRuntimeDependencies();
	TArray<FName> GetPlatformRuntimeDependencies() const;
	void CalculateCookDependencies(FGenerationHelper* GenerationHelper, bool bGenerated,
		const TArray<FAssetDependency>* ExtraARDependencies, FBuildResultDependenciesMap* ExtraBuildResultDependencies);
	void RecordPlatformBuildDependencies();
	void RecordCookImportsCheckerData();
	/** Whether this commit saves a package. Still true if the save is then skipped or fails. */
	bool IsSavingPackage() const;
	/** Log that the package is not being saved, and why. */
	void LogRejectedSave(FStringView RejectionReason) const;

	TArray<IPackageWriter::FCommitAttachmentInfo> GetCommitAttachments();
	IPackageWriter::EWriteOptions GetCommitWriteOptions() const;
	static void AddDependency(TMap<FPackageData*, EInstigator>& InDependencies, FPackageData* PackageData, bool bHard);

	/** Investigates and logs TargetPlatform vs UsedInGame runtime dependencies. */
	void DebugAnalyzeDependencies();

	// General Package Data
	FCookDirector& Cooker;
	FPackageData& PackageData;
	TArray<const ITargetPlatform*> PlatformsForPackage;
	TMap<FPackageData*, EInstigator> PlatformAgnosticDependencies;
	struct FPlatformDiscoveryData
	{
		TMap<FPackageData*, EInstigator> RuntimeDependencies;
		TSet<FPackageData*> BuildDependencies;
	};
	TArray<FPlatformDiscoveryData, TInlineAllocator<1>> PlatformDependencies;
	/**
	 * The TargetPlatform runtime dependencies captured from the first platform that saved successfully, read by
	 * DebugAnalyzeDependencies. Only populated when bRuntimeDependenciesDebug.
	 */
	TArray<FName> DebugTargetPlatformDependencies;
	/** The platform DebugTargetPlatformDependencies was captured from; null if no platform saved successfully. */
	const ITargetPlatform* DebugTargetPlatform = nullptr;
	FIncrementalCookAttachments PlatformCookAttachments;
	TOptional<TArray<FShaderHash>> ShaderMapHashes;
	FTickStackData& StackData;
	UPackage* Package;
	const FString PackageName;
	FString Filename;
	uint32 SaveFlags = 0;
	bool bHasTimeOut = false;
	bool bHasRetryErrorCode = false;
	bool bPlatformAgnosticDependenciesCalculated = false;
	bool bAnySaveSucceeded = false;
	/**
	 * Whether SavePackage is called for the package and SavePackageResult holds what it returned. False for commits
	 * that only record data about the package: build dependencies, and generators that do not save a package.
	 */
	bool bSavesPackage = false;

	// Variable Section: General Package Data that is delay-loaded the first time we save a platform
	UObject* Map = nullptr;
	EObjectFlags FlagsToCook = RF_Public;
	bool bHasDelayLoaded = false;
	bool bContainsMap = false;

	// Variable Section: Per-platform data, only valid in PerPlatform callbacks
	const ITargetPlatform* TargetPlatform = nullptr;
	FCookSavePackageContext* CookContext = nullptr;
	/**
	 * Information about the cook, and collector of some non-package data from Serialize, that is stored on the
	 * FArchives used by the cook for reference from UObject::Serialize functions.
	 */
	TOptional<FArchiveCookContext> ArchiveCookContext;
	FSavePackageContext* SavePackageContext = nullptr;
	ICookedPackageWriter* PackageWriter = nullptr;
	FString PlatFilename;
	FSavePackageResultStruct SavePackageResult;
	FImportsCheckerData ImportsCheckerData;
	int32 PlatformIndex = -1;
	EReachability CommitType = static_cast<EReachability>(0);
	/**
	 * Whether SetupPlatform decided to save the package for the platform: Success if so, otherwise NothingToCook or
	 * Error for why not. Success describes only the setup, not the save or the commit.
	 */
	IPackageWriter::ECommitStatus PlatformSetupResult = IPackageWriter::ECommitStatus::NotCommitted;
	bool bEndianSwap = false;
	/** Whether SetupWorldForPlatform initialized the World, and whether it had to initialize the world as a whole. */
	bool bWorldInitializedForPlatform = false;
	bool bWorldInitializationForPlatformWasForced = false;

	friend class FCookDirector;
};

} // namespace UE::Cook;
