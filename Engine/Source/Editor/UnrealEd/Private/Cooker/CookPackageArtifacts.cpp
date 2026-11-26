// Copyright Epic Games, Inc. All Rights Reserved.

#include "CookPackageArtifacts.h"

#include "Algo/BinarySearch.h"
#include "Algo/Sort.h"
#include "Cooker/CookArtifact.h"
#include "Algo/Unique.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Cooker/CookAssetRegistryAccessTracker.h"
#include "Cooker/CookConfigAccessTracker.h"
#include "Cooker/CookDependency.h"
#include "Cooker/CookDependencyContext.h"
#include "Cooker/CookEvents.h"
#include "Cooker/CookGenerationHelper.h"
#include "Cooker/CookGlobalDependencies.h"
#include "Cooker/ObjectRedirectCookDependency.h"
#include "Cooker/PackageBuildDependencyTracker.h"
#include "CookOnTheSide/CookLog.h"
#include "CookPackageSplitter.h"
#include "Cooker/PackageDigest.h"
#include "Cooker/TargetDomainUtils.h"
#include "DerivedDataBuildDefinition.h"
#include "DerivedDataBuildKey.h"
#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintGraphBridge.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Hash/Blake3.h"
#include "Interfaces/IPluginManager.h"
#include "IO/IoChunkId.h"
#include "IO/PackageId.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "Misc/StringBuilder.h"
#include "Modules/ModuleManager.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinarySerialization.h"
#include "Serialization/CompactBinaryWriter.h"
#include "UObject/CoreRedirects.h"
#include "UObject/ICookInfo.h"
#include "UObject/LinkerLoad.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "VerseVM/VVMPackageName.h"

#include <atomic>

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor/IEditorKismetUtilsProvider.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Level.h"
#include "Engine/LevelScriptActor.h"
#include "Engine/LevelScriptBlueprint.h"
#include "Engine/World.h"
#include "Factories/BlueprintFactory.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "UObject/ObjectRedirector.h"
#endif

namespace UE::Cook
{

// Bump PackageArtifactsVersion version when the serialization of PackageArtifacts has changed and we want to add
// backwards compatibility rather than invalidating everything.
constexpr uint32 PackageArtifactsVersion = 0x00000004;

static const FUtf8StringView PackageArtifactsAttachmentKey = UTF8TEXTVIEW("meta.cook.artifacts");
static const FUtf8StringView BuildDefinitionsAttachmentKey = UTF8TEXTVIEW("meta.cook.builddefinitions");
static const FUtf8StringView ImportsCheckerAttachmentKey = UTF8TEXTVIEW("meta.cook.importexport");
static const FUtf8StringView LogMessagesAttachmentKey = UTF8TEXTVIEW("meta.cook.logs");

/** Given A and B equal ignoring case, whether A's exact spelling sorts before B's. */
static bool IsExactSpellingLess(FName A, FName B)
{
	return !A.IsEqual(B, ENameCase::CaseSensitive) && FCString::Strcmp(*FNameBuilder(A), *FNameBuilder(B)) < 0;
}

/**
 * Package-name order for storage: FName's case-insensitive order, with names equal ignoring case ordered by exact
 * spelling, so a following Algo::Unique keeps the same spelling every run.
 */
static bool IsPackageNameLessForStorage(FName A, FName B)
{
	const int32 Compare = A.Compare(B);
	return Compare != 0 ? Compare < 0 : IsExactSpellingLess(A, B);
}

/** FCookDependency::operator<, with IsPackageNameLessForStorage between two package-name dependencies. */
static bool IsDependencyLessForStorage(const FCookDependency& A, const FCookDependency& B)
{
	if (A.GetType() == B.GetType())
	{
		switch (A.GetType())
		{
		case ECookDependency::TransitiveBuild:
		case ECookDependency::Package:
		case ECookDependency::RedirectionTarget:
			return IsPackageNameLessForStorage(A.GetPackageName(), B.GetPackageName());
		default:
			break;
		}
	}
	return A < B;
}

static void SortDependenciesForStorage(TArray<FCookDependency>& Dependencies)
{
	Algo::Sort(Dependencies, IsDependencyLessForStorage);
}

static void SortPackageNamesForStorage(TArray<FName>& PackageNames)
{
	Algo::Sort(PackageNames, IsPackageNameLessForStorage);
}

namespace TargetDomainDepsCache
{

/**
 * Incremented by every event after which FPackageRuleCache queries on-disk existence again: a finished package load, a
 * module load or unload, a plugin mount or unmount, and a config section reload.
 */
static std::atomic<uint64> GStateEpoch{ 0 };

static void BumpStateEpoch()
{
	GStateEpoch.fetch_add(1, std::memory_order_relaxed);
}

static uint64 GetStateEpoch()
{
	return GStateEpoch.load(std::memory_order_relaxed);
}

/** Registers the epoch delegates once. Returns false off the game thread, where the caller must not use the caches. */
static bool EnsureStateEpochTracking()
{
	if (!IsInGameThread())
	{
		return false;
	}
	static bool bRegistered = []()
		{
			FDelegateHandle EndLoadPackageHandle = FCoreUObjectDelegates::OnEndLoadPackage.AddLambda(
				[](const FEndLoadPackageContext&) { BumpStateEpoch(); });
			FDelegateHandle ModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddLambda(
				[](FName, EModuleChangeReason) { BumpStateEpoch(); });
			IPluginManager& PluginManager = IPluginManager::Get();
			FDelegateHandle PluginMountedHandle = PluginManager.OnNewPluginMounted().AddLambda(
				[](IPlugin&) { BumpStateEpoch(); });
			FDelegateHandle PluginUnmountedHandle = PluginManager.OnPluginUnmounted().AddLambda(
				[](IPlugin&) { BumpStateEpoch(); });
			FDelegateHandle ConfigSectionsChangedHandle = FCoreDelegates::TSOnConfigSectionsChanged().AddLambda(
				[](const FString&, const TSet<FString>&) { BumpStateEpoch(); });
			// The lambdas live in this module, which can be unloaded before the delegates' owners broadcast again.
			FCoreDelegates::OnPreExit.AddLambda(
				[EndLoadPackageHandle, ModulesChangedHandle, PluginMountedHandle, PluginUnmountedHandle,
				ConfigSectionsChangedHandle]()
				{
					FCoreUObjectDelegates::OnEndLoadPackage.Remove(EndLoadPackageHandle);
					FModuleManager::Get().OnModulesChanged().Remove(ModulesChangedHandle);
					IPluginManager& ExitPluginManager = IPluginManager::Get();
					ExitPluginManager.OnNewPluginMounted().Remove(PluginMountedHandle);
					ExitPluginManager.OnPluginUnmounted().Remove(PluginUnmountedHandle);
					FCoreDelegates::TSOnConfigSectionsChanged().Remove(ConfigSectionsChangedHandle);
				});
			return true;
		}();
	return bRegistered;
}

static bool GEnabled = true;
static FAutoConsoleVariableRef CVarEnabled(
	TEXT("cook.TargetDomainDependenciesCache"),
	GEnabled,
	TEXT("Cook only: if true (default), TargetDomain dependency collection uses the package rule cache and the sorted ")
	TEXT("save merge; the output is identical either way."),
	ECVF_Default);

/**
 * Whether a Collect call uses the rule cache and the sorted save merge. The rule cache relies on the state epoch
 * delegates and game-thread-only state, so only the cook commandlet's game thread uses them; other callers run
 * uncached.
 */
static bool ShouldUseCaches()
{
	return GEnabled && IsRunningCookCommandlet() && EnsureStateEpochTracking();
}

} // namespace TargetDomainDepsCache

// Verse stores its fingerprint in UPackage::SavedHash after it creates the UPackage and generates the fingerprint.
// We use that as the digest for incremental cook.
static UE::EditorDomain::FPackageDigest GetVersePackageDigest(FName PackageName)
{
	UE::EditorDomain::FPackageDigest Result;
	if (const UPackage* Package = FindObjectFast<UPackage>(nullptr, PackageName))
	{
		const FIoHash SavedHash = Package->GetSavedHash();
		if (!SavedHash.IsZero())
		{
			Result.Hash = SavedHash;
			Result.Status = UE::EditorDomain::FPackageDigest::EStatus::Successful;
		}
	}
	return Result;
}

// Whether a package is one of the Verse packages that Verse stores a fingerprint for (see GetVersePackageDigest):
// /<Mount>/_Verse, /<Mount>/_Verse/Assets or /<Mount>/_Verse/VNI/<Module>. Other packages under _Verse, such as
// script reflection's /<Mount>/_Verse/ScriptReflection/..., have no fingerprint.
static bool IsFingerprintedVersePackage(FName PackageName)
{
	return !::Verse::FPackageName::GetVersePackageNameFromUPackagePath(PackageName).IsNone();
}

bool FBuildDependencySet::HasKeyMatch(FName PackageName, const ITargetPlatform* TargetPlatform,
	FGenerationHelper* GenerationHelper)
{
	if (!bValid)
	{
		return false;
	}
	if (StoredKey.IsZero())
	{
		return false;
	}
	if (CurrentKey.IsZero())
	{
		ECurrentKeyResult Result = TryCalculateCurrentKey(PackageName, TargetPlatform, GenerationHelper,
			false /* bUpdateValues */);
		if (Result != ECurrentKeyResult::Success)
		{
			CurrentKey.Reset();
			return false;
		}
	}
	return CurrentKey == StoredKey;
}

FBuildDependencySet::ECurrentKeyResult FBuildDependencySet::TryCalculateCurrentKey(FName PackageName,
	const ITargetPlatform* TargetPlatform, FGenerationHelper* GenerationHelper,
	bool bUpdateValues, TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages)
{
	return TryCalculateCurrentKeyInternal(PackageName, TargetPlatform, GenerationHelper, bUpdateValues, OutMessages,
		nullptr /* OutUnsetConfigIndices */);
}

FBuildDependencySet::ECurrentKeyResult FBuildDependencySet::TryCalculateCurrentKeyInternal(FName PackageName,
	const ITargetPlatform* TargetPlatform, FGenerationHelper* GenerationHelper,
	bool bUpdateValues, TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages, TArray<int32>* OutUnsetConfigIndices)
{
	// ResolveUnsetTieValues binary-searches the indices, so they must be only this call's, in ascending order.
	check(!OutUnsetConfigIndices || OutUnsetConfigIndices->IsEmpty());
	IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
	if (PackageName.IsNone())
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("PackageName is not set."));
		return ECurrentKeyResult::Error;
	}
	if (!AssetRegistry)
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("AssetRegistry is unavailable."));
		return ECurrentKeyResult::Error;
	}
	UE::EditorDomain::IPackageDigestCache* DigestCache = UE::EditorDomain::IPackageDigestCache::Get();
	if (!DigestCache)
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("The package digest cache is unavailable."));
		return ECurrentKeyResult::Error;
	}
	
	FBlake3 KeyBuilder;

	FBlake3Hash GlobalDependencies = GetGlobalDependenciesHash(TargetPlatform);
	KeyBuilder.Update(&GlobalDependencies, sizeof(GlobalDependencies));

	ECurrentKeyResult Result = ECurrentKeyResult::Success;
	FCookDependencyContext Context(&KeyBuilder,
		[&Result, OutMessages](ELogVerbosity::Type Verbosity, FString&& Message, bool bInvalidated)
		{
			if (OutMessages)
			{
				OutMessages->Emplace(Verbosity, MoveTemp(Message));
			}

			if (bInvalidated)
			{
				ECurrentKeyResult NewResult = Verbosity <= ELogVerbosity::Error
					? ECurrentKeyResult::Error : ECurrentKeyResult::Invalidated;
				Result = FMath::Max(Result, NewResult);
			}
		},
		PackageName);

	// The BuildDependencies have already been sorted, and the CookDependency sort
	// function sorts CookDependencies of the same type together. This allows us
	// to create batches for CookDependencies with Update functions that benefit
	// from being updated in batches.
	int32 NumDependencies = Dependencies.Num();
	for (int32 BatchStart = 0; BatchStart < NumDependencies; )
	{
		ECookDependency BatchCategory = Dependencies[BatchStart].GetType();
		int32 BatchEnd = BatchStart + 1;
		while (BatchEnd < NumDependencies && Dependencies[BatchEnd].GetType() == BatchCategory)
		{
			++BatchEnd;
		}
		TArrayView<FCookDependency> Batch(Dependencies.GetData() + BatchStart, BatchEnd - BatchStart);
		const int32 BatchFirstIndex = BatchStart;
		BatchStart += Batch.Num();

		// Some CookDependency types can not handle Update being called, because their Update relies on functions
		// only available outside of the CoreUObject module. Handle those types.
		switch (BatchCategory)
		{
		case ECookDependency::Package:
		{
			for (FCookDependency& PackageDependency : Batch)
			{
				FName DependencyPackageName = PackageDependency.GetPackageName();
				UE::EditorDomain::FPackageDigest PackageDigest = DigestCache->GetPackageDigest(DependencyPackageName);
				if (!PackageDigest.IsSuccessful() && GenerationHelper)
				{
					// Keep the EditorDomain's answer (e.g. DoesNotExistInAssetRegistry, which is hashed as zero below)
					// unless the GenerationHelper knows the package; its failure digest carries no status of its own.
					UE::EditorDomain::FPackageDigest GeneratedPackageDigest =
						GenerationHelper->GetPackageDigest(DependencyPackageName, TargetPlatform);
					if (GeneratedPackageDigest.IsSuccessful())
					{
						PackageDigest = MoveTemp(GeneratedPackageDigest);
					}
				}
				if (!PackageDigest.IsSuccessful() && IsFingerprintedVersePackage(DependencyPackageName))
				{
					// Verse packages are generated in memory and their digests are stored on the UPackage via
					// SetSavedHash/GetSavedHash, rather than in the places GetPackageDigest will look.
					PackageDigest = GetVersePackageDigest(DependencyPackageName);
					if (!PackageDigest.IsSuccessful())
					{
						Context.LogInvalidated(FString::Printf(
							TEXT("PackageDependency invalidated: No digest found for Verse package %s."),
							*DependencyPackageName.ToString()));
						continue;
					}
				}
				if (PackageDigest.IsSuccessful())
				{
					FBlake3Hash ConvertedHash = FCookDependency::ConvertToHash(PackageDigest.Hash);
					if (bUpdateValues)
					{
						PackageDependency.SetValue(ConvertedHash);
					}
					KeyBuilder.Update(&ConvertedHash.GetBytes(), sizeof(ConvertedHash.GetBytes()));
					
					continue;
				}
				else if (PackageDigest.Status == UE::EditorDomain::FPackageDigest::EStatus::DoesNotExistInAssetRegistry)
				{
					FBlake3Hash Hash = FBlake3Hash::Zero;
					if (bUpdateValues)
					{
						PackageDependency.SetValue(Hash);
					}

					KeyBuilder.Update(&Hash.GetBytes(), sizeof(Hash.GetBytes()));
					continue;
				}

				Context.LogError(FString::Printf(
					TEXT("PackageDependency failed: Could not create PackageDigest for %s: %s"),
					*DependencyPackageName.ToString(), *PackageDigest.GetStatusString()));
			}
			break;
		}

		case ECookDependency::Config:
		{
#if UE_WITH_CONFIG_TRACKING
			using namespace UE::ConfigAccessTracking;
			FCookConfigAccessTracker& ConfigTracker = FCookConfigAccessTracker::Get();
#endif
			for (int32 BatchIndex = 0; BatchIndex < Batch.Num(); ++BatchIndex)
			{
				FCookDependency& ConfigDependency = Batch[BatchIndex];
				FString Value;
#if UE_WITH_CONFIG_TRACKING
				Value = ConfigTracker.GetValue(ConfigDependency.GetConfigAccessData());
#endif
				uint8 Marker = 0;
				KeyBuilder.Update(&Marker, sizeof(Marker));
				if (!Value.IsEmpty())
				{
					FBlake3Hash ConvertedHash = FCookDependency::ConvertToHash(FUtf8String(Value));
					if (bUpdateValues)
					{
						ConfigDependency.SetValue(ConvertedHash);
					}
					KeyBuilder.Update(&ConvertedHash.GetBytes(), sizeof(ConvertedHash.GetBytes()));
				}
				else if (OutUnsetConfigIndices)
				{
					OutUnsetConfigIndices->Add(BatchFirstIndex + BatchIndex);
				}
			}
			break;
		}

		case ECookDependency::NativeClass:
		{
			UE::EditorDomain::TryAppendClassDigests(Batch, KeyBuilder, Context, bUpdateValues);
			break;
		}

		case ECookDependency::RedirectionTarget:
		{
			TArray<FName, TInlineAllocator<10>> PackageNames;
			PackageNames.Reserve(Batch.Num());
			for (const FCookDependency& RedirectionDependency : Batch)
			{
				PackageNames.Add(RedirectionDependency.GetPackageName());
			}

			TArray<FBlake3Hash> Hashes;
			Hashes.SetNum(PackageNames.Num());
			FCoreRedirects::GetHashOfRedirectsAffectingPackages(PackageNames, Hashes);

			for (int Index = 0; Index < Hashes.Num(); ++Index)
			{
				const FBlake3Hash& Hash = Hashes[Index];
				FCookDependency& RedirectionDependency = Batch[Index];

				if (bUpdateValues)
				{
					RedirectionDependency.SetValue(Hash);
				}
				KeyBuilder.Update(&Hash, sizeof(Hash));
			}

			break;
		}

		default:
			for (FCookDependency& BatchDependency : Batch)
			{
				FBlake3Hash Hash;
				BatchDependency.UpdateHash(Context, &Hash);
				if (bUpdateValues)
				{
					BatchDependency.SetValue(Hash);
				}
			}
			break;
		}
	}

	if (Result != ECurrentKeyResult::Error) // -V547
	{
		CurrentKey = KeyBuilder.Finalize();
	}
	return Result;
}

bool FBuildDependencySet::TryGetModifiedDependencies(FName PackageName, const ITargetPlatform* TargetPlatform,
	FGenerationHelper* GenerationHelper, TArray<FString>& OutModifiedDependencies) const
{
	if (!bValid)
	{
		return false;
	}
	if (StoredKey.IsZero())
	{
		return false;
	}
	if (PackageName.IsNone())
	{
		return false;
	}
	UE::EditorDomain::IPackageDigestCache* DigestCache = UE::EditorDomain::IPackageDigestCache::Get();
	if (!DigestCache)
	{
		return false;
	}

	for (const FCookDependency& Dependency : Dependencies)
	{
		// Some CookDependency types can not handle Update being called, because their Update relies on functions
		// only available outside of the CoreUObject module. Handle those types.
		switch (Dependency.GetType())
		{
		case ECookDependency::Package:
		{
			FName DependencyPackageName = Dependency.GetPackageName();
			UE::EditorDomain::FPackageDigest PackageDigest = DigestCache->GetPackageDigest(DependencyPackageName);
			if (!PackageDigest.IsSuccessful() && GenerationHelper)
			{
				UE::EditorDomain::FPackageDigest GeneratedPackageDigest =
					GenerationHelper->GetPackageDigest(DependencyPackageName, TargetPlatform);
				if (GeneratedPackageDigest.IsSuccessful())
				{
					PackageDigest = MoveTemp(GeneratedPackageDigest);
				}
			}
			if (!PackageDigest.IsSuccessful() && IsFingerprintedVersePackage(DependencyPackageName))
			{
				PackageDigest = GetVersePackageDigest(DependencyPackageName);
			}
			if (!PackageDigest.IsSuccessful())
			{
				OutModifiedDependencies.Add(FString::Printf(TEXT("%s: %s: Could not get current PackageDigest"),
					LexToString(Dependency.GetType()), *Dependency.GetDebugIdentifier()));
			}
			else
			{
				FBlake3Hash CurrentValue = FCookDependency::ConvertToHash(PackageDigest.Hash);
				if (CurrentValue != Dependency.GetHashValue())
				{
					OutModifiedDependencies.Add(FString::Printf(TEXT("%s: %s: %s -> %s"),
						LexToString(Dependency.GetType()), *Dependency.GetDebugIdentifier(),
						*LexToString(Dependency.GetHashValue()), *LexToString(CurrentValue)));
				}
			}
			break;
		}

		case ECookDependency::Config:
		{
#if UE_WITH_CONFIG_TRACKING
			using namespace UE::ConfigAccessTracking;
			FCookConfigAccessTracker& ConfigTracker = FCookConfigAccessTracker::Get();
#endif
			FString Value;
#if UE_WITH_CONFIG_TRACKING
			Value = ConfigTracker.GetValue(Dependency.GetConfigAccessData());
#endif
			FBlake3Hash CurrentValue = FCookDependency::ConvertToHash(FUtf8String(Value));
			if (CurrentValue != Dependency.GetHashValue())
			{
				OutModifiedDependencies.Add(FString::Printf(TEXT("%s: %s: %s -> %s"),
					LexToString(Dependency.GetType()), *Dependency.GetDebugIdentifier(),
					*LexToString(Dependency.GetHashValue()), *LexToString(CurrentValue)));
			}
			break;
		}

		case ECookDependency::NativeClass:
		{
			FStringView ClassPath = Dependency.GetClassPath();
			TOptional<FBlake3Hash> CurrentValue = UE::EditorDomain::TryGetClassDigest(FTopLevelAssetPath(ClassPath));
			if (!CurrentValue)
			{
				OutModifiedDependencies.Add(FString::Printf(TEXT("%s: %s: Could not get current ClassDigest"),
					LexToString(Dependency.GetType()), *Dependency.GetDebugIdentifier()));
			}
			else if (*CurrentValue != Dependency.GetHashValue())
			{
				OutModifiedDependencies.Add(FString::Printf(TEXT("%s: %s: %s -> %s"),
					LexToString(Dependency.GetType()), *Dependency.GetDebugIdentifier(),
					*LexToString(Dependency.GetHashValue()), *LexToString(*CurrentValue)));
			}
			break;
		}

		case ECookDependency::RedirectionTarget:
		{
			FName DependencyPackageName = Dependency.GetPackageName();

			TArray<FName, TInlineAllocator<1>> PackageNames;
			PackageNames.Add(DependencyPackageName);
			TArray<FBlake3Hash> Hashes;
			Hashes.SetNum(PackageNames.Num());
			FCoreRedirects::GetHashOfRedirectsAffectingPackages(PackageNames, Hashes);

			FBlake3Hash& CurrentValue = Hashes[0];
			if (CurrentValue != Dependency.GetHashValue())
			{
				OutModifiedDependencies.Add(FString::Printf(TEXT("%s: %s: %s -> %s"),
					LexToString(Dependency.GetType()), *Dependency.GetDebugIdentifier(),
					*LexToString(Dependency.GetHashValue()), *LexToString(CurrentValue)));
			}
			break;
		}

		default:
		{
			FBlake3 KeyBuilder;
			FCookDependencyContext Context(&KeyBuilder,
				[&OutModifiedDependencies, &Dependency](ELogVerbosity::Type Verbosity, FString&& Message, bool bInvalidated)
				{
					if (bInvalidated)
					{
						OutModifiedDependencies.Add(FString::Printf(TEXT("%s: %s: ReportInvalidated was called : %s"),
							LexToString(Dependency.GetType()), *Dependency.GetDebugIdentifier(), *Message));
					}
				},
				PackageName);
	
			FBlake3Hash CurrentValue;
			Dependency.UpdateHash(Context, &CurrentValue);
			if (CurrentValue != Dependency.GetHashValue())
			{
				OutModifiedDependencies.Add(FString::Printf(TEXT("%s: %s: %s -> %s"),
					LexToString(Dependency.GetType()), *Dependency.GetDebugIdentifier(),
					*LexToString(Dependency.GetHashValue()), *LexToString(CurrentValue)));
			}
			break;
		}
		}
	}
	return true;
}

void FBuildDependencySet::Empty()
{
	Dependencies.Empty();
	StoredKey = FIoHash::Zero;
	CurrentKey = FIoHash::Zero;
	bValid = false;
}

bool FBuildDependencySet::TryLoad(FCbFieldView InFieldView)
{
	Empty();

	for (FCbFieldViewIterator FieldView(InFieldView.CreateViewIterator()); FieldView; )
	{
		const FCbFieldViewIterator Last = FieldView;
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("Name")))
		{
			if (!LoadFromCompactBinary(FieldView++, Name))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("StoredKey")))
		{
			if (!LoadFromCompactBinary(FieldView++, StoredKey))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("Dependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Dependencies))
			{
				return false;
			}
		}
		if (FieldView == Last)
		{
			++FieldView;
		}
	}
	bValid = true;
	return true;
}

void FBuildDependencySet::Save(FCbWriter& Writer) const
{
	Writer.BeginObject();
	Writer << "Name" << Name;
	Writer << "StoredKey" << StoredKey;
	if (!Dependencies.IsEmpty())
	{
		Writer << "Dependencies" << Dependencies;
	}
	Writer.EndObject();
}

FBuildResultDependenciesMap FBuildDependencySet::CollectLoadedPackage(const UPackage* Package,
	TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages)
{
	FBuildResultDependenciesMap ResultDependencies;
	TArray<FName> UnusedRuntimeDependencies;
	if (!TryCollectInternal(ResultDependencies, UnusedRuntimeDependencies, OutMessages,
		BuildResult::NAME_Load, Package, nullptr /* TargetPlatform */,
		TConstArrayView<FName>() /* UntrackedSoftPackageReferences */, nullptr /* GenerationHelper */,
		false /* bGenerated */))
	{
		return FBuildResultDependenciesMap();
	}

	// Sort and remove duplicates in the results from TryCollectInternal.
	for (TPair<FName, TArray<FCookDependency>>& ResultPair : ResultDependencies)
	{
		SortDependenciesForStorage(ResultPair.Value);
		ResultPair.Value.SetNum(Algo::Unique(ResultPair.Value), EAllowShrinking::Yes);
	}
	return ResultDependencies;
}

enum class EPackageMountPoint
{
	Transient,
	Script,
	Content,
	GeneratedContent,
};
static EPackageMountPoint GetPackageMountPoint(FName PackageName)
{
	TStringBuilder<256> StringBuffer;
	PackageName.ToString(StringBuffer);
	if (
		// Some packages get renamed to "TrashedPackage" during blueprint compilation and are no longer valid for
		// saving but might have been dereferenced by TObjectPtr during PostLoad/PreSave. We need to discard these
		// packages, which we can do by requiring a valid package name; all valid packages start with /MountPoint/.
		!StringBuffer.ToView().StartsWith('/') ||
		// Ignore /Memory and /Temp packages
		FPackageName::IsMemoryPackage(StringBuffer) ||
		FPackageName::IsTempPackage(StringBuffer) ||
		FPackageName::IsInEngineTransientPackages(StringBuffer))
	{
		return EPackageMountPoint::Transient;
	}
	if (FPackageName::IsScriptPackage(StringBuffer))
	{
		return EPackageMountPoint::Script;
	}
	if (ICookPackageSplitter::IsUnderGeneratedPackageSubPath(StringBuffer))
	{
		return EPackageMountPoint::GeneratedContent;
	}
	return EPackageMountPoint::Content;
}

/** Identifies the exact string of a name, including its case, unlike FName's case-insensitive comparisons. */
static uint64 GetExactNameKey(FName Name)
{
	return (static_cast<uint64>(Name.GetDisplayIndex().ToUnstableInt()) << 32)
		| static_cast<uint32>(Name.GetNumber());
}

/** AssetRegistry.DoesPackageExistOnDisk; OutCorrectCaseName, if given, receives an existing package's spelling. */
static bool QueryPackageExistsOnDisk(IAssetRegistry& AssetRegistry, FName PackageName, FName* OutCorrectCaseName)
{
	FString CorrectCaseString;
	const bool bExists = AssetRegistry.DoesPackageExistOnDisk(PackageName,
		OutCorrectCaseName ? &CorrectCaseString : nullptr);
	if (bExists && OutCorrectCaseName)
	{
		*OutCorrectCaseName = FName(*CorrectCaseString);
	}
	return bExists;
}

/**
 * Package-rule inputs of one TryCollectInternal call on the game thread. Mount points and object-redirect dependencies
 * are pure functions of the name; on-disk existence is reused only while the state epoch is unchanged.
 */
class FPackageRuleCache
{
public:
	FPackageRuleCache()
		: StateEpoch(TargetDomainDepsCache::GetStateEpoch())
	{
		check(IsInGameThread());
	}

	EPackageMountPoint GetMountPoint(FName PackageName)
	{
		// Bounds memory at roughly 8 MB; refilling after a reset costs one classification per name.
		constexpr int32 MaxSessionEntries = 1 << 18;
		// Unlocked: game thread only.
		check(IsInGameThread());
		static TMap<uint64, EPackageMountPoint> SessionMountPoints;

		const uint64 Key = GetExactNameKey(PackageName);
		if (const EPackageMountPoint* Found = SessionMountPoints.Find(Key))
		{
			return *Found;
		}
		if (SessionMountPoints.Num() >= MaxSessionEntries)
		{
			SessionMountPoints.Reset();
		}
		const EPackageMountPoint MountPoint = GetPackageMountPoint(PackageName);
		SessionMountPoints.Add(Key, MountPoint);
		return MountPoint;
	}

	/** OutCorrectCaseName, if given, receives the AssetRegistry's on-disk spelling when the package exists. */
	bool DoesPackageExistOnDisk(IAssetRegistry& AssetRegistry, FName PackageName, FName* OutCorrectCaseName = nullptr)
	{
		const uint64 CurrentEpoch = TargetDomainDepsCache::GetStateEpoch();
		if (CurrentEpoch != StateEpoch)
		{
			ExistsOnDisk.Reset();
			StateEpoch = CurrentEpoch;
		}
		const uint64 Key = GetExactNameKey(PackageName);
		FExistsOnDiskEntry* Entry = ExistsOnDisk.Find(Key);
		// An entry recorded without the spelling is queried again when a caller asks for it.
		if (!Entry || (OutCorrectCaseName && Entry->bExists && Entry->CorrectCaseName.IsNone()))
		{
			Entry = &ExistsOnDisk.FindOrAdd(Key);
			Entry->bExists = QueryPackageExistsOnDisk(AssetRegistry, PackageName,
				OutCorrectCaseName ? &Entry->CorrectCaseName : nullptr);
		}
		if (OutCorrectCaseName && Entry->bExists)
		{
			*OutCorrectCaseName = Entry->CorrectCaseName;
		}
		return Entry->bExists;
	}

	FCookDependency GetObjectRedirectDependency(FName PackageName)
	{
		const uint64 Key = GetExactNameKey(PackageName);
		if (const FCookDependency* Found = ObjectRedirectDependencies.Find(Key))
		{
			return *Found;
		}
		return ObjectRedirectDependencies.Add(Key, UE::Cook::CreateObjectRedirectDependency(PackageName));
	}

private:
	struct FExistsOnDiskEntry
	{
		bool bExists = false;
		/** Only set when a caller asked for it; None otherwise. */
		FName CorrectCaseName;
	};
	TMap<uint64, FExistsOnDiskEntry> ExistsOnDisk;
	TMap<uint64, FCookDependency> ObjectRedirectDependencies;
	uint64 StateEpoch = 0;
};

static EPackageMountPoint GetPackageMountPoint(FName PackageName, FPackageRuleCache* RuleCache)
{
	return RuleCache ? RuleCache->GetMountPoint(PackageName) : GetPackageMountPoint(PackageName);
}

/**
 * The AssetRegistry's on-disk spelling of a package is also written back to InOutPackageName, so the recorded spelling
 * does not depend on which spelling was collected first.
 */
static bool DoesPackageExistOnDiskCanonicalizeCase(IAssetRegistry& AssetRegistry, FName& InOutPackageName,
	FPackageRuleCache* RuleCache)
{
	FName CorrectCaseName;
	const bool bExists = RuleCache
		? RuleCache->DoesPackageExistOnDisk(AssetRegistry, InOutPackageName, &CorrectCaseName)
		: QueryPackageExistsOnDisk(AssetRegistry, InOutPackageName, &CorrectCaseName);
	if (bExists && !CorrectCaseName.IsNone() && CorrectCaseName == InOutPackageName)
	{
		InOutPackageName = CorrectCaseName;
	}
	return bExists;
}

static bool DoesPackageExistOnDisk(IAssetRegistry& AssetRegistry, FName PackageName, FPackageRuleCache* RuleCache)
{
	return RuleCache ? RuleCache->DoesPackageExistOnDisk(AssetRegistry, PackageName)
		: AssetRegistry.DoesPackageExistOnDisk(PackageName);
}

static FCookDependency GetObjectRedirectDependency(FName PackageName, FPackageRuleCache* RuleCache)
{
	return RuleCache ? RuleCache->GetObjectRedirectDependency(PackageName)
		: UE::Cook::CreateObjectRedirectDependency(PackageName);
}

/** The AssetRegistry's on-disk spelling of PackageName if it has one, otherwise PackageName unchanged. */
static FName CanonicalizePackageNameCase(IAssetRegistry& AssetRegistry, FName PackageName, FPackageRuleCache* RuleCache)
{
	DoesPackageExistOnDiskCanonicalizeCase(AssetRegistry, PackageName, RuleCache);
	return PackageName;
}

/**
 * TSet::Add replaces an element that is equal ignoring case, so the stored spelling would be the last one added. Keep
 * the exact spelling that sorts first instead.
 */
static void AddPackageNameForStorage(TSet<FName>& PackageNames, FName PackageName)
{
	FName* Existing = PackageNames.Find(PackageName);
	if (!Existing)
	{
		PackageNames.Add(PackageName);
	}
	else if (IsExactSpellingLess(PackageName, *Existing))
	{
		*Existing = PackageName;
	}
}

static void JoinMessagesIntoErrorReason(FStringBuilderBase& OutText,
	TArray<TPair<ELogVerbosity::Type, FString>>& Messages)
{
	if (Messages.IsEmpty())
	{
		OutText << TEXT(".");
	}
	else
	{
		OutText << TEXT(":");
		for (TPair<ELogVerbosity::Type, FString>& MessagePair : Messages)
		{
			OutText << TEXT("\n\t") << MessagePair.Value;
		}
	}
}

/**
 * Go through all the imports of a package using the LinkerLoad and create an object redirector dependency for each import.
 * 
 * Here is an example of why we need this : Plugin 1 from DLC1 has package A, plugin 2 from DLC2 has package B. Package A contains an object 
 * redirector A.A -> B.B. Package C from DLC2 has an import (a pointer) to B.B.
 * When doing a multiproduct cook of package C, plugin 1 is not loaded because it is not needed for DLC2. The dependencies of package C will
 * contain a redirector dependency for package B. This dependency will track any redirector where B is a source or target of a redirection. In this
 * case there is no redirector so the hash will be equivalent to 0.
 * Now if I run a regular cook, I have all the plugins loaded. So when I cook package C, the redirector dependency for package B will find the object
 * redirect package A and use it to compute the hash. The dependencies are now different from the multiproduct cook.
 * 
 */
static void CollectObjectRedirectDependencies(IAssetRegistry& AssetRegistry, const UPackage* Package,
	TArray<FCookDependency>& Dependencies, FPackageRuleCache* RuleCache)
{
	const FLinkerLoad* LinkerLoad = Package->GetLinker();
	if (!LinkerLoad)
	{
		return;
	}
	
	TSet<FName> UniqueImportNames;
	// The package name parsed from an import's path comes from the root of its outer chain, so once one import with a
	// given root has produced a package name, the others with that root cannot add a dependency and are not parsed.
	const bool bSkipKnownRoots = RuleCache != nullptr;
	TSet<FPackageIndex> RootsWithPackageName;
	FString PathName;
	for(int ArrayIndex = 0; ArrayIndex < LinkerLoad->ImportMap.Num(); ++ArrayIndex)
	{
		FPackageIndex Index = FPackageIndex::FromImport(ArrayIndex);

		FPackageIndex RootIndex = Index;
		if (bSkipKnownRoots)
		{
			while (!LinkerLoad->ImpExp(RootIndex).OuterIndex.IsNull())
			{
				RootIndex = LinkerLoad->ImpExp(RootIndex).OuterIndex;
			}
			if (RootsWithPackageName.Contains(RootIndex))
			{
				continue;
			}
		}
		PathName.Reset();
		LinkerLoad->BuildPathName(PathName, Index);

		FSoftObjectPath ObjectPath(PathName);
		FName ImportPackageName = ObjectPath.GetLongPackageFName();
		
		if (ImportPackageName.IsNone())
		{
			continue;
		}
		if (bSkipKnownRoots)
		{
			RootsWithPackageName.Add(RootIndex);
		}

		bool bAlreadyInSet = false;
		UniqueImportNames.Add(ImportPackageName, &bAlreadyInSet);

		if (bAlreadyInSet)
		{
			continue;
		}

		EPackageMountPoint MountPoint = GetPackageMountPoint(ImportPackageName, RuleCache);
		switch (MountPoint)
		{

		case EPackageMountPoint::Content:
			Dependencies.Add(GetObjectRedirectDependency(
				CanonicalizePackageNameCase(AssetRegistry, ImportPackageName, RuleCache), RuleCache));
			break;


		case EPackageMountPoint::Transient:
		case EPackageMountPoint::Script:
		case EPackageMountPoint::GeneratedContent:
		default:
			break;
		}
	}
}

/**
 * Every valid, non-transient blueprint in Package: top-level ones and nested ones, such as a level script blueprint
 * (outered to its ULevel) or a sequence director blueprint. Objects with another external package (one file per actor)
 * belong to that package. Blueprints and structs hold no blueprints, so their subobjects are not visited.
 */
static void GetPackageBlueprints(const UPackage* Package, TArray<UBlueprint*>& OutBlueprints)
{
	TArray<UObject*> PendingObjects;
	GetObjectsWithPackage(Package, PendingObjects, EGetObjectsFlags::None, RF_Transient);
	TArray<UObject*> Inners;
	while (!PendingObjects.IsEmpty())
	{
		UObject* Object = PendingObjects.Pop(EAllowShrinking::No);
		if (!IsValid(Object))
		{
			continue;
		}
		if (UBlueprint* Blueprint = Cast<UBlueprint>(Object))
		{
			OutBlueprints.Add(Blueprint);
			continue;
		}
		if (Object->IsA<UStruct>())
		{
			continue;
		}
		Inners.Reset();
		GetObjectsWithOuter(Object, Inners, EGetObjectsFlags::None, RF_Transient);
		for (UObject* Inner : Inners)
		{
			const UPackage* ExternalPackage = Inner->GetExternalPackage();
			if (!ExternalPackage || ExternalPackage == Package)
			{
				PendingObjects.Add(Inner);
			}
		}
	}
}

/**
 * The blueprints and user-defined structs whose changes recompile Blueprint: the set
 * FBlueprintEditorUtils::EnsureCachedDependenciesUpToDate caches, including the dependencies of the macro libraries it
 * uses. Gathered from the current graphs; Blueprint's CachedDependencies and its up-to-date flag are neither read nor
 * written.
 */
static void GatherBlueprintCompileDependencies(const UBlueprint* Blueprint,
	TSet<TWeakObjectPtr<UBlueprint>>& OutDependencies, TSet<TWeakObjectPtr<UStruct>>& OutUDSDependencies)
{
	IBlueprintGraphBridge& Bridge = GetBlueprintGraphBridge();
	Bridge.GatherDependencies(Blueprint, OutDependencies, OutUDSDependencies);

	TArray<const UBlueprint*, TInlineAllocator<8>> PendingMacroLibraries;
	TSet<const UBlueprint*> QueuedMacroLibraries;
	auto QueueMacroLibraries = [Blueprint, &PendingMacroLibraries, &QueuedMacroLibraries]
		(const TSet<TWeakObjectPtr<UBlueprint>>& Dependencies)
		{
			for (const TWeakObjectPtr<UBlueprint>& Dependency : Dependencies)
			{
				const UBlueprint* DependencyBlueprint = Dependency.Get();
				if (DependencyBlueprint && DependencyBlueprint != Blueprint
					&& DependencyBlueprint->BlueprintType == BPTYPE_MacroLibrary)
				{
					bool bAlreadyQueued = false;
					QueuedMacroLibraries.Add(DependencyBlueprint, &bAlreadyQueued);
					if (!bAlreadyQueued)
					{
						PendingMacroLibraries.Add(DependencyBlueprint);
					}
				}
			}
		};
	QueueMacroLibraries(OutDependencies);

	TSet<TWeakObjectPtr<UBlueprint>> MacroDependencies;
	TSet<TWeakObjectPtr<UStruct>> MacroUDSDependencies;
	while (!PendingMacroLibraries.IsEmpty())
	{
		const UBlueprint* MacroLibrary = PendingMacroLibraries.Pop(EAllowShrinking::No);
		MacroDependencies.Reset();
		MacroUDSDependencies.Reset();
		Bridge.GatherDependencies(MacroLibrary, MacroDependencies, MacroUDSDependencies);
		QueueMacroLibraries(MacroDependencies);
		OutDependencies.Append(MacroDependencies);
		OutUDSDependencies.Append(MacroUDSDependencies);
	}
}

/**
 * Declares the packages the compile of every blueprint in the package depends on (non-native parents, interfaces,
 * dependency blueprints and user-defined structs), including nested blueprints such as the level script blueprint.
 * Declared rather than tracked, so they do not depend on which process compiled the blueprint, and gathered from the
 * graphs rather than read from UBlueprint::CachedDependencies, which can be stale while flagged up to date and holds
 * weak pointers that a garbage collection can clear.
 */
static void AddBlueprintCompileDependencies(const UPackage* Package, TArray<FCookDependency>& OutDependencies)
{
	// The blueprint graph bridge, and blueprint and class state, are game thread only.
	check(IsInGameThread());
	UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED();

	const FName PackageName = Package->GetFName();
	TArray<FName, TInlineAllocator<8>> HierarchyPackages;
	auto AddPackageOf = [&HierarchyPackages, PackageName](const UStruct* Struct)
		{
			const FName StructPackage = Struct->GetPackage()->GetFName();
			if (StructPackage != PackageName)
			{
				HierarchyPackages.AddUnique(StructPackage);
			}
		};
	auto AddNonNativeClass = [&AddPackageOf](const UClass* Class)
		{
			if (Class && !Class->HasAnyClassFlags(CLASS_Native))
			{
				AddPackageOf(Class);
			}
		};

	// Collected first: gathering the dependencies must not run under the UObject hash lock.
	TArray<UBlueprint*> Blueprints;
	GetPackageBlueprints(Package, Blueprints);
	TSet<TWeakObjectPtr<UBlueprint>> CompileDependencies;
	TSet<TWeakObjectPtr<UStruct>> CompileUDSDependencies;
	for (const UBlueprint* Blueprint : Blueprints)
	{
		for (const UClass* Class = Blueprint->ParentClass; Class && !Class->HasAnyClassFlags(CLASS_Native);
			Class = Class->GetSuperClass())
		{
			AddNonNativeClass(Class);
		}
		for (const FBPInterfaceDescription& InterfaceDescription : Blueprint->ImplementedInterfaces)
		{
			AddNonNativeClass(InterfaceDescription.Interface.Get());
		}

		CompileDependencies.Reset();
		CompileUDSDependencies.Reset();
		GatherBlueprintCompileDependencies(Blueprint, CompileDependencies, CompileUDSDependencies);
		for (const TWeakObjectPtr<UBlueprint>& Dependency : CompileDependencies)
		{
			if (const UBlueprint* DependencyBlueprint = Dependency.Get())
			{
				AddNonNativeClass(DependencyBlueprint->GeneratedClass);
			}
		}
		for (const TWeakObjectPtr<UStruct>& Dependency : CompileUDSDependencies)
		{
			if (const UStruct* Struct = Dependency.Get(); Struct && !Struct->IsNative())
			{
				AddPackageOf(Struct);
			}
		}
	}

	Algo::Sort(HierarchyPackages, FNameLexicalLess());
	for (FName HierarchyPackage : HierarchyPackages)
	{
		OutDependencies.Add(FCookDependency::Package(HierarchyPackage));
	}
}

bool FBuildDependencySet::TryCollectInternal(FBuildResultDependenciesMap& InOutResultDependencies,
	TArray<FName>& InOutRuntimeDependencies, TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages,
	FName DefaultBuildResult, const UPackage* Package, const ITargetPlatform* TargetPlatform,
	TConstArrayView<FName> UntrackedSoftPackageReferences, FGenerationHelper* GenerationHelper, bool bGenerated)
{
	if (!Package)
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("Invalid null package."));
		return false;
	}
	IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
	if (!AssetRegistry)
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("AssetRegistry is unavailable."));
		return false;
	}
	UE::EditorDomain::IPackageDigestCache* DigestCache = UE::EditorDomain::IPackageDigestCache::Get();
	if (!DigestCache)
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("The package digest cache is unavailable."));
		return false;
	}

	TOptional<FPackageRuleCache> RuleCacheStorage;
	if (TargetDomainDepsCache::ShouldUseCaches())
	{
		RuleCacheStorage.Emplace();
	}
	FPackageRuleCache* RuleCache = RuleCacheStorage.GetPtrOrNull();

	TArray<FCookDependency> DefaultResultDependencies;
	// Skip the multiple reallocations for an array that grows from 0 to 128, for performance, but then
	// reallocate according to normal TArray growth to reduce spike memory use.
	DefaultResultDependencies.Empty(128);

	FName PackageName = Package->GetFName();
	DefaultResultDependencies.Add(FCookDependency::Package(PackageName));
	// Save only: the Save list includes the Load list anyway, and under Editor reachability every Package entry of the
	// Load list is also stored as a runtime dependency, which these must not become.
	if (DefaultBuildResult == BuildResult::NAME_Save)
	{
		AddBlueprintCompileDependencies(Package, DefaultResultDependencies);
	}

#if UE_WITH_PACKAGE_ACCESS_TRACKING
	FPackageBuildDependencyTracker& Tracker = FPackageBuildDependencyTracker::Get();

	if (Tracker.IsEnabled())
	{
		TArray<TPair<FBuildDependencyAccessData, FResultProjectionList>> AccessDatas
			= Tracker.GetAccessDatas(PackageName);

		for (TPair<FBuildDependencyAccessData, FResultProjectionList>& Pair : AccessDatas)
		{
			FBuildDependencyAccessData& AccessData = Pair.Key;
			if (AccessData.TargetPlatform == TargetPlatform || AccessData.TargetPlatform == nullptr)
			{
				FResultProjectionList& ProjectionList = Pair.Value;
				constexpr bool bAutoTransitiveDependenciesEnabled = false;

				if (ProjectionList.bHasAll)
				{
					// A ProjectionList created by AddProjectionAll. It is empty other than the bHasAll flag.
					// A caller has requested that we add all build dependencies of the referenced package
					// as dependencies of this package.
					if (!bAutoTransitiveDependenciesEnabled)
					{
						// We have not yet enabled marking the auto-added dependencies from TObjectPtr resolve
						// as transitive, because it causes a performance regression and we are still working on fixing the
						// regression.
						DefaultResultDependencies.Add(FCookDependency::Package(AccessData.ReferencedPackage));
					}
					else
					{
						// TObjectPtr UE::BuildProjection::All dependencies are added as transitive build dependencies.
						// We have to do this to be conservative, since we do not know which bytes from the target are
						// dependended upon and which of the target's build dependencies influence those bytes.
						DefaultResultDependencies.Add(FCookDependency::TransitiveBuild(AccessData.ReferencedPackage));
					}
				}
				else
				{
					// A ProjectionList including a list of 1) native classes and 2) named subsets of the given package's
					// build dependencies - we need to add the native classes and that subset as build dependencies of
					// this package.
					for (FTopLevelAssetPath ClassPath : ProjectionList.Classes)
					{
						DefaultResultDependencies.Add(FCookDependency::NativeClass(WriteToString<256>(ClassPath)));
					}

					for (FName ResultProjection : ProjectionList.ResultProjections)
					{
						if (ResultProjection == UE::Cook::ResultProjection::PackageAndClass)
						{
							DefaultResultDependencies.Add(FCookDependency::Package(AccessData.ReferencedPackage));
						}
						else
						{
							if (OutMessages)
							{
								OutMessages->Emplace(ELogVerbosity::Error, FString::Printf(
									TEXT("When saving %s, found ResultProjection %s, which is a system-specific ResultProjection, and this is not yet implemented. ")
									TEXT("Find the call to UE_COOK_RESULTPROJECTION_SCOPED passing in this name and remove it."),
									*PackageName.ToString(), *ResultProjection.ToString()));
							}
							return false;
						}
					}
				}
			}
		}
	}
	else
#endif
	{
		// When PackageAccessTracking is disabled, defensively treat all asset dependencies as transitive build
		// dependencies.
		TArray<FName> AssetDependencies;
		if (!bGenerated)
		{
			AssetRegistry->GetDependencies(PackageName, AssetDependencies,
				UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Game);
			for (FName AssetDependency : AssetDependencies)
			{
				DefaultResultDependencies.Add(FCookDependency::TransitiveBuild(AssetDependency));
			}
		}
	}

	// For dependencies which don't exist on disk, add a package dependency. This will allow us to detect the 
	// need to recook if that dependency is later recreated on disk. 
	TArray<FName> AssetDependencies;
	AssetRegistry->GetDependencies(PackageName, AssetDependencies, UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Hard);
	AssetRegistry->GetDependencies(PackageName, AssetDependencies, UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Soft);

	for (FName AssetDependency : AssetDependencies)
	{
		TStringBuilder<256> DependencyName(InPlace, AssetDependency);
		if (!FPackageName::IsScriptPackage(DependencyName)
			&& !IsFingerprintedVersePackage(AssetDependency)
			&& !DoesPackageExistOnDisk(*AssetRegistry, AssetDependency, RuleCache))
		{
			DefaultResultDependencies.Add(FCookDependency::Package(AssetDependency));
		}
	}

#if UE_WITH_CONFIG_TRACKING
	{
		using namespace UE::ConfigAccessTracking;
		FCookConfigAccessTracker& ConfigTracker = FCookConfigAccessTracker::Get();
		if (ConfigTracker.IsEnabled())
		{
			TArray<FConfigAccessData> ConfigKeys = ConfigTracker.GetPackageRecords(PackageName, TargetPlatform);
			for (const FConfigAccessData& ConfigKey : ConfigKeys)
			{
				DefaultResultDependencies.Add(FCookDependency::Config(ConfigKey));
			}
		}
	}
#endif

	{
		UE::CookAssetRegistryAccessTracker::FCookAssetRegistryAccessTracker& AssetRegistryTracker = UE::CookAssetRegistryAccessTracker::FCookAssetRegistryAccessTracker::Get();
		TArray<UE::CookAssetRegistryAccessTracker::FRecord> Records = AssetRegistryTracker.GetRecords(PackageName, TargetPlatform);
		for (const UE::CookAssetRegistryAccessTracker::FRecord& Record : Records)
		{
			DefaultResultDependencies.Add(FCookDependency::AssetRegistryQuery(Record.Filter));

			if (Record.bAddPackageDependencies)
			{
				// Add as package dependency each package from the result of the query.
				TSet<FName> ResultPackageNames;
				AssetRegistry->EnumerateAssets(Record.Filter, [&ResultPackageNames](const FAssetData& AssetData)
					{
						ResultPackageNames.Add(AssetData.PackageName);
						return true;
					}, UE::AssetRegistry::EEnumerateAssetsFlags::None);

				for (const FName& ResultPackageName : ResultPackageNames)
				{
					DefaultResultDependencies.Add(FCookDependency::Package(ResultPackageName));
				}
			}
		}
	}

	if (!UntrackedSoftPackageReferences.IsEmpty())
	{
		TArray<FCookDependency>& SaveDependencies = InOutResultDependencies.FindOrAdd(BuildResult::NAME_Save);
		for (FName SoftPackageReference : UntrackedSoftPackageReferences)
		{
			SaveDependencies.Add(FCookDependency::RedirectionTarget(SoftPackageReference));
		}
	}

	CollectObjectRedirectDependencies(*AssetRegistry, Package, DefaultResultDependencies, RuleCache);

	// Put the Dependencies we have collected onto the requested DefaultBuildResult
	InOutResultDependencies.FindOrAdd(DefaultBuildResult).Append(MoveTemp(DefaultResultDependencies));

	// If we have any RuntimeDependencies, they will cause some BuildDependencies in the SaveBuildResult, so add a SaveBuildResult
	// output if we don't already have one.
	if (!InOutRuntimeDependencies.IsEmpty())
	{
		InOutResultDependencies.FindOrAdd(BuildResult::NAME_Save);
	}

	// All Dependencies have been gathered. Format the lists for TryCalculateCurrentKey and for storage.

	for (TPair<FName, TArray<FCookDependency>>& ResultPair : InOutResultDependencies)
	{
		TArray<FCookDependency>& ResultDependencies = ResultPair.Value;
		// Settings dependencies - Expand transitive dependencies on SettingsObjects into the list of dependencies
		// recorded for that settings object.
		TSet<const UObject*> SettingsDependencies;
		ResultDependencies.RemoveAllSwap([&SettingsDependencies](const FCookDependency& Dependency)
			{
				if (Dependency.GetType() == ECookDependency::SettingsObject)
				{
					SettingsDependencies.Add(Dependency.GetSettingsObject());
					return true;
				}
				return false;
			},
			EAllowShrinking::No);
		for (const UObject* SettingsObject : SettingsDependencies)
		{
			// We rely on the object to be rooted because we use its pointer as a key for the lifetime of
			// the cook process, so it being garbage collected and something else allocated on the same
			// pointer would break our key. IsRooted should have been validated by
			// FCookDependency::SettingsObject.
			check(SettingsObject->IsRooted());
			FCookDependencyGroups::FRecordedDependencies& IncludeDependencies =
				FCookDependencyGroups::Get().FindOrCreate(reinterpret_cast<UPTRINT>(SettingsObject));
			if (!IncludeDependencies.bInitialized)
			{
				IncludeDependencies.Dependencies = CollectSettingsObject(SettingsObject,
					&IncludeDependencies.Messages);
				IncludeDependencies.bInitialized = true;
			}
			if (!IncludeDependencies.Dependencies.IsValid())
			{
				if (OutMessages)
				{
					TStringBuilder<256> ErrorText;
					ErrorText << TEXT("Dependencies for SettingsObject ") << SettingsObject->GetPathName()
						<< TEXT(" are unavailable");
					JoinMessagesIntoErrorReason(ErrorText, IncludeDependencies.Messages);
					OutMessages->Emplace(ELogVerbosity::Error, FString(*ErrorText));
				}
				return false;
			}

			for (const FCookDependency& IncludeDependency : IncludeDependencies.Dependencies.GetDependencies())
			{
				// Recursive SettingsDependencies are not allowed. We haven't needed them yet, and not supporting them allows
				// prevents the need for cycle detection.
				if (IncludeDependency.GetType() == ECookDependency::SettingsObject)
				{
					if (OutMessages)
					{
						OutMessages->Emplace(ELogVerbosity::Error, FString::Printf(
							TEXT("Settings dependency on object %s, but that object has a recursive Settings dependency on %s, and recursive Settings dependencies are not supported."),
							*SettingsObject->GetPathName(), *IncludeDependency.GetSettingsObject()->GetPathName()));
					}
					return false;
				}
				ResultDependencies.Add(IncludeDependency);
			}
		}

		// Process some rules for Package dependencies
		TSet<FName> RedirectionTargets;
		for (TArray<FCookDependency>::TIterator Iter(ResultDependencies); Iter; ++Iter)
		{
			FCookDependency& Dependency = *Iter;
			if (Dependency.GetType() == ECookDependency::RedirectionTarget)
			{
				const FName CanonicalName = CanonicalizePackageNameCase(*AssetRegistry, Dependency.GetPackageName(),
					RuleCache);
				if (!CanonicalName.IsEqual(Dependency.GetPackageName(), ENameCase::CaseSensitive))
				{
					Dependency = FCookDependency::RedirectionTarget(CanonicalName);
				}
				continue;
			}
			if (Dependency.GetType() == ECookDependency::TransitiveBuild ||
				Dependency.GetType() == ECookDependency::Package)
			{
				FName DependencyName = Dependency.GetPackageName();
				// Remove transitive dependencies to self, for performance. But keep the package dependency to
				// self; every cooked package has its EditorDomain package as a dependency.
				if (Dependency.GetType() == ECookDependency::TransitiveBuild && DependencyName == PackageName)
				{
					Iter.RemoveCurrentSwap();
					continue;
				}

				// We do not hash dependencies to non-content packages (e.g. temp, memory, script),
				// so remove package or transitive package dependencies to them.
				EPackageMountPoint MountPoint = GetPackageMountPoint(DependencyName, RuleCache);
				if (MountPoint != EPackageMountPoint::Content && MountPoint != EPackageMountPoint::GeneratedContent)
				{
					Iter.RemoveCurrentSwap();
					continue;
				}

				// Remove package dependencies to generated packages, except for a generated package's dependency to
				// itself. We do not yet support the availability of the digest of other generated packages when
				// requested from the savepackage and dependency collection of a generated package or a generator; 
				// the digests only become available when the target generated package is saved, which can happen after
				// the save of the packages that refer to it. TransitiveBuild dependencies are keepable, because they
				// do not require any information about the target package at the time of dependencywrite other than
				// its name.
				if (Dependency.GetType() == ECookDependency::Package
					&& MountPoint == EPackageMountPoint::GeneratedContent && DependencyName != PackageName)
				{
					Iter.RemoveCurrentSwap();
					continue;
				}

				if (MountPoint != EPackageMountPoint::GeneratedContent)
				{
					bool bPackageExistOnDisk = DoesPackageExistOnDiskCanonicalizeCase(*AssetRegistry, DependencyName,
						RuleCache);
					if (!DependencyName.IsEqual(Dependency.GetPackageName(), ENameCase::CaseSensitive))
					{
						PRAGMA_DISABLE_DEPRECATION_WARNINGS
						if (Dependency.GetType() == ECookDependency::Package)
						{
							Dependency = FCookDependency::Package(DependencyName);
						}
						else if (Dependency.IsAlsoAddRuntimeDependency())
						{
							Dependency = FCookDependency::TransitiveBuildAndRuntime(DependencyName);
						}
						else
						{
							Dependency = FCookDependency::TransitiveBuild(DependencyName);
						}
						PRAGMA_ENABLE_DEPRECATION_WARNINGS
					}
					if (!bPackageExistOnDisk)
					{
						TStringBuilder<256> DependencyNameStr(InPlace, DependencyName);
						UPackage* DependencyPackage = FindPackage(nullptr, *DependencyNameStr);

						// If the package is a newly created package (in-memory package) then ignore it.
						// In-memory packages are ignored because we can't compute their digest. Only packages on disk have a digest.
						// Verse packages are the exception: the Verse compiler stores their digest as the package's
						// SavedHash (see GetVersePackageDigest), and a missing hash invalidates the key.
						if (DependencyPackage && DependencyPackage->HasAnyPackageFlags(PKG_NewlyCreated)
							&& !IsFingerprintedVersePackage(DependencyName))
						{
							Iter.RemoveCurrentSwap();
							continue;
						}
						// else the package is not on disk, in-memory and not newly created. This can happen for packages
						// with soft dependencies which have been deleted from disk - register it to the dependencies
						// so that we can later detect if it's been re-added and recook packages that depend on it.
					}

					// Package dependencies of all kinds (Runtime, Build, TransitiveBuild) also cause RedirectionTarget
					// dependencies (only applies to non-generated packages).
					AddPackageNameForStorage(RedirectionTargets, DependencyName);
				}

				// Deprecated TransitiveBuildAndRuntime dependencies can also cause runtime dependencies;
				// convert them to separate dependencies now.
				if (Dependency.GetType() == ECookDependency::TransitiveBuild && ResultPair.Key == BuildResult::NAME_Save)
				{
					PRAGMA_DISABLE_DEPRECATION_WARNINGS;
					if (Dependency.IsAlsoAddRuntimeDependency())
					{
						InOutRuntimeDependencies.Add(DependencyName);
						// Remove the IsAlsoRuntimeDependency flag
						Dependency = FCookDependency::TransitiveBuild(DependencyName);
					}
					PRAGMA_ENABLE_DEPRECATION_WARNINGS;
				}
			}
		}

		if (ResultPair.Key == BuildResult::NAME_Save)
		{
			// Pull transient packages out of the runtime dependencies for performance; we don't need them for
			// deciding what gets cooked. 
			// Runtime dependencies also cause RedirectionTarget dependencies, so record those.
			for (TArray<FName>::TIterator Iter(InOutRuntimeDependencies); Iter; ++Iter)
			{
				FName DependencyPackageName = *Iter;
				EPackageMountPoint MountPoint = GetPackageMountPoint(DependencyPackageName, RuleCache);
				switch (MountPoint)
				{
				case EPackageMountPoint::GeneratedContent:
					// No need for redirection dependencies for generated packages.
					break;
				case EPackageMountPoint::Content:
					// Keep it
					DependencyPackageName = CanonicalizePackageNameCase(*AssetRegistry, DependencyPackageName, RuleCache);
					*Iter = DependencyPackageName;
					AddPackageNameForStorage(RedirectionTargets, DependencyPackageName);
					break;

				// Do not add redirection dependencies for native package. Those dependencies are too wide and already
				// included in schema hash or package digest.
				case EPackageMountPoint::Script:
					break;

				default:
					Iter.RemoveCurrentSwap();
					break;
				}
			}
		}

		// Put all the extra redirection dependencies into BuildDependencies
		for (FName RedirectionTarget : RedirectionTargets)
		{
			ResultDependencies.Add(FCookDependency::RedirectionTarget(RedirectionTarget));
			ResultDependencies.Add(GetObjectRedirectDependency(RedirectionTarget, RuleCache));
		}
	}
	return true;
}

FBuildDependencySet FBuildDependencySet::CollectSettingsObject(const UObject* Object,
	TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages)
{
	if (!Object)
	{
		if (OutMessages)
		{
			OutMessages->Emplace(ELogVerbosity::Error, TEXT("Invalid null Object."));
		}
		return FBuildDependencySet();
	}

	UClass* Class = Object->GetClass();
	if (!Class->HasAnyClassFlags(CLASS_Config | CLASS_PerObjectConfig))
	{
		if (OutMessages)
		{
			OutMessages->Emplace(ELogVerbosity::Error, FString::Printf(
				TEXT("Class %s is not a config class."), *Class->GetPathName()));
		}
		return FBuildDependencySet();
	}
	if (!Class->HasAnyClassFlags(CLASS_PerObjectConfig) && Object != Class->GetDefaultObject())
	{
		if (OutMessages)
		{
			OutMessages->Emplace(ELogVerbosity::Error, FString::Printf(
				TEXT("Class %s is not a per-object-config class."), *Class->GetPathName()));
		}
		return FBuildDependencySet();
	}

	TArray<FCookDependency> BuildDependencies;
	TArray<UE::ConfigAccessTracking::FConfigAccessData> ConfigDatas;
	const_cast<UObject*>(Object)->LoadConfig(nullptr /* ConfigClass */, nullptr /* Filename */,
		UE::LCPF_None /* PropagationFlags */, nullptr /* PropertyToLoad */, &ConfigDatas);
	BuildDependencies.Reserve(ConfigDatas.Num() + 1);
	for (const UE::ConfigAccessTracking::FConfigAccessData& ConfigData : ConfigDatas)
	{
		BuildDependencies.Add(UE::Cook::FCookDependency::Config(ConfigData));
	}

	// In addition to adding the config dependencies, add a dependency on the class schema. If the current class has
	// config fields A,B,C, we add dependencies on those config values. But if the class header is modified to have
	// additional config field D then we need to rebuild packages that depend on it to record the new dependency on D.
	UClass* NativeClass = Class;
	while (NativeClass && !NativeClass->IsNative())
	{
		NativeClass = NativeClass->GetSuperClass();
	}
	if (NativeClass)
	{
		BuildDependencies.Add(UE::Cook::FCookDependency::NativeClass(NativeClass));
	}

	Algo::Sort(BuildDependencies);
	BuildDependencies.SetNum(Algo::Unique(BuildDependencies));
	FBuildDependencySet Result;
	Result.SetNormalizedDependencies(MoveTemp(BuildDependencies));
	Result.SetValid(true);
	return Result;
}

FPackageArtifacts::FPackageArtifacts()
{
	LoadBuildDependencies.SetName(BuildResult::NAME_Load);
	SaveBuildDependencies.SetName(BuildResult::NAME_Save);
}

FBuildDependencySet& FPackageArtifacts::FindOrAddBuildDependencySet(FName ResultName)
{
	if (ResultName == BuildResult::NAME_Save)
	{
		return SaveBuildDependencies;
	}
	else if (ResultName == BuildResult::NAME_Load)
	{
		return LoadBuildDependencies;
	}
	else
	{
		// Not yet implemented
		check(false);
		return SaveBuildDependencies;
	}
}

FBuildDependencySet* FPackageArtifacts::FindBuildDependencySet(FName ResultName)
{
	if (ResultName == BuildResult::NAME_Save)
	{
		return &SaveBuildDependencies;
	}
	else if (ResultName == BuildResult::NAME_Load)
	{
		return &LoadBuildDependencies;
	}
	else
	{
		return nullptr;
	}
}

bool FPackageArtifacts::HasSaveResults() const
{
	return bHasSaveResults;
}

bool FPackageArtifacts::HasKeyMatch(const ITargetPlatform* TargetPlatform, FGenerationHelper* GenerationHelper)
{
	return bValid && SaveBuildDependencies.HasKeyMatch(PackageName, TargetPlatform, GenerationHelper);
}

bool FPackageArtifacts::TryGetModifiedDependencies(const ITargetPlatform* TargetPlatform,
	FGenerationHelper* GenerationHelper, TArray<FString>& OutModifiedDependencies) const
{
	if (!bValid)
	{
		return false;
	}
	return SaveBuildDependencies.TryGetModifiedDependencies(PackageName, TargetPlatform, GenerationHelper,
		OutModifiedDependencies);
}

TOptional<bool> FPackageArtifacts::GetIsPackageModified() const
{
	if (!bValid)
	{
		return TOptional<bool>();
	}
	IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
	if (!AssetRegistry)
	{
		return TOptional<bool>();
	}

	TOptional<FAssetPackageData> CurrentValue = AssetRegistry->GetAssetPackageDataCopy(PackageName);
	if (!CurrentValue)
	{
		return TOptional<bool>();
	}
	return TOptional<bool>(CurrentValue->GetPackageSavedHash() != StoredPackageSavedHash);
}

FBuildDependencySet::ECurrentKeyResult FPackageArtifacts::TryCalculateCurrentKey(const ITargetPlatform* TargetPlatform,
	FGenerationHelper* GenerationHelper, bool bUpdateValues, TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages)
{
	return SaveBuildDependencies.TryCalculateCurrentKey(PackageName, TargetPlatform, GenerationHelper, bUpdateValues,
		OutMessages);
}

void FPackageArtifacts::Empty()
{
	SaveBuildDependencies.Empty();
	LoadBuildDependencies.Empty();
	RuntimeDependencies.Empty();
	PackageName = FName();
	bHasSaveResults = false;
	bValid = false;
}

}

bool LoadFromCompactBinary(FCbObjectView ObjectView, UE::Cook::FPackageArtifacts& Artifacts)
{
	using namespace UE::Cook;

	Artifacts.Empty();
	int32 Version = -1;

	for (FCbFieldViewIterator FieldView(ObjectView.CreateViewIterator()); FieldView; )
	{
		const FCbFieldViewIterator Last = FieldView;
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("Version")))
		{
			Version = FieldView.AsInt32();
			if ((FieldView++).HasError() || Version != PackageArtifactsVersion)
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("HasSaveResults")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.bHasSaveResults))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("SaveBuildDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.SaveBuildDependencies))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("LoadBuildDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.LoadBuildDependencies))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("RuntimeDependencies")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.RuntimeDependencies))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("PackageSavedHash")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.StoredPackageSavedHash))
			{
				return false;
			}
		}
		if (FieldView.GetName().Equals(UTF8TEXTVIEW("IoStoreChunkId")))
		{
			if (!LoadFromCompactBinary(FieldView++, Artifacts.IoStoreChunkId))
			{
				return false;
			}
		}
		if (FieldView == Last)
		{
			++FieldView;
		}
	}
	if (Version == -1)
	{
		return false;
	}
	Artifacts.bValid = true;
	return true;
}

FCbWriter& operator<<(FCbWriter& Writer, const UE::Cook::FPackageArtifacts& Artifacts)
{
	using namespace UE::Cook;

	Writer.BeginObject();
	Writer << "Version" << PackageArtifactsVersion;
	Writer << "HasSaveResults" << Artifacts.bHasSaveResults;
	if (Artifacts.SaveBuildDependencies.IsValid())
	{
		Writer << "SaveBuildDependencies" << Artifacts.SaveBuildDependencies;
	}
	if (Artifacts.LoadBuildDependencies.IsValid())
	{
		Writer << "LoadBuildDependencies" << Artifacts.LoadBuildDependencies;
	}
	if (!Artifacts.RuntimeDependencies.IsEmpty())
	{
		Writer << "RuntimeDependencies" << Artifacts.RuntimeDependencies;
	}
	Writer << "PackageSavedHash" << Artifacts.StoredPackageSavedHash;
	Writer << "IoStoreChunkId" << Artifacts.IoStoreChunkId;

	Writer.EndObject();
	return Writer;
}

namespace UE::Cook
{

FCookDependencyGroups& FCookDependencyGroups::Get()
{
	static FCookDependencyGroups Singleton;
	return Singleton;
}

FCookDependencyGroups::FRecordedDependencies& FCookDependencyGroups::FindOrCreate(UPTRINT Key)
{
	return Groups.FindOrAdd(Key);
}

FBuildDefinitionList FBuildDefinitionList::Collect(const UPackage* Package, const ITargetPlatform* TargetPlatform,
	TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages)
{
	using namespace UE::DerivedData;

	FBuildDefinitionList Result;

	// TODO_BuildDefinitionList: Calculate and store BuildDefinitionList on the PackageData, or collect it here from some other source.
	if (Result.Definitions.IsEmpty())
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("Not yet implemented"));
		return FBuildDefinitionList();
	}

	TArray<FBuildDefinition>& Defs = Result.Definitions;
	Algo::Sort(Defs, [](const FBuildDefinition& A, const FBuildDefinition& B)
		{
			return A.GetKey().Hash < B.GetKey().Hash;
		});

	return Result;
}

void FBuildDefinitionList::Empty()
{
	Definitions.Empty();
}

}

bool LoadFromCompactBinary(FCbObject&& Object, UE::Cook::FBuildDefinitionList& Definitions)
{
	using namespace UE::DerivedData;

	FCbField DefinitionsField = Object["BuildDefinitions"];
	FCbArray DefinitionsArrayField = DefinitionsField.AsArray();
	if (DefinitionsField.HasError())
	{
		return false;
	}
	TArray<FBuildDefinition>& Defs = Definitions.Definitions;
	Defs.Empty(DefinitionsArrayField.Num());
	for (FCbField& BuildDefinitionObj : DefinitionsArrayField)
	{
		FOptionalBuildDefinition BuildDefinition = FBuildDefinition::Load(TEXTVIEW("TargetDomainBuildDefinitionList"),
			BuildDefinitionObj.AsObject());
		if (!BuildDefinition)
		{
			Defs.Empty();
			return false;
		}
		Defs.Add(MoveTemp(BuildDefinition).Get());
	}

	return true;
}

FCbWriter& operator<<(FCbWriter& Writer, const UE::Cook::FBuildDefinitionList& Definitions)
{
	using namespace UE::DerivedData;

	Writer.BeginObject();
	Writer.BeginArray("BuildDefinitions");
	for (const FBuildDefinition& BuildDefinition : Definitions.Definitions)
	{
		BuildDefinition.Save(Writer);
	}
	Writer.EndArray();
	return Writer;
}

namespace UE::Cook
{

/** Wrapper around TArray<FLogReplicationData> so we can serialize is as FCbObject instead of FCbArray. */
struct FLogMessagesArray
{
public:
	TArray<FReplicatedLogData>& Array;

public:
	FLogMessagesArray(TArray<FReplicatedLogData>& InLogMessages)
		: Array(InLogMessages)
	{
	}

private:
	friend bool LoadFromCompactBinary(FCbFieldView FieldView, UE::Cook::FLogMessagesArray& LogMessages)
	{
		return LoadFromCompactBinary(FieldView["Logs"], LogMessages.Array);
	}
	friend FCbWriter& operator<<(FCbWriter& Writer, const UE::Cook::FLogMessagesArray& LogMessages)
	{
		Writer.BeginObject();
		Writer << "Logs" << const_cast<FLogMessagesArray&>(LogMessages).Array;
		Writer.EndObject();
		return Writer;
	}
};

void FIncrementalCookAttachments::Empty()
{
	Artifacts.Empty();
	BuildDefinitions.Empty();
	AdditionalAttachments.Reset();
}

template <typename WritableType>
static void AddAttachment(UE::Cook::Artifact::FAppendPackageMetaDataContext& Context,
	WritableType&& Writable, FUtf8StringView AttachmentKey)
{
	FCbWriter Writer;
	Writer << Writable;
	Context.SetAttachment(FName(AttachmentKey), Writer.Save().AsObject(), Artifact::Attachment);
}

void FIncrementalCookAttachments::AppendCommitAttachments(UE::Cook::Artifact::FAppendPackageMetaDataContext& Context)
{
	if (Artifacts.IsValid())
	{
		AddAttachment(Context, Artifacts, PackageArtifactsAttachmentKey);
	}
	for (const IPackageWriter::FCommitAttachmentInfo& Attachment : AdditionalAttachments)
	{
		Context.SetAttachment(Attachment.Key, Attachment.Value, Attachment.FieldStorage);
	}
	if (!BuildDefinitions.Definitions.IsEmpty())
	{
		AddAttachment(Context, BuildDefinitions, BuildDefinitionsAttachmentKey);
	}
	if (!ImportsCheckerData.IsEmpty())
	{
		AddAttachment(Context, ImportsCheckerData, ImportsCheckerAttachmentKey);
	}
	if (!LogMessages.IsEmpty())
	{
		AddAttachment(Context, FLogMessagesArray(LogMessages), LogMessagesAttachmentKey);
	}
}

/**
 * Whether a class package is generated in memory, such as a Verse package: it has no on-disk source for an incremental
 * cook to compare, so a TransitiveBuild dependency on it would never count as unmodified.
 */
static bool IsInMemoryClassPackage(const UPackage* ClassPackage)
{
	return ClassPackage->HasAnyPackageFlags(PKG_InMemoryOnly)
		|| FPackageName::IsVersePackage(FNameBuilder(ClassPackage->GetFName()));
}

/**
 * Packages of the non-native class chain of every saved export: an object's cooked bytes change when any non-native
 * ancestor changes, which a Package dependency on the class package does not see. Uses the ImportsChecker export list,
 * so stripped objects and garbage do not count. Classes in packages generated in memory are skipped.
 */
static TArray<FName> GetSavedExportClassChainPackages(const UPackage* Package,
	const FImportsCheckerData& ImportsCheckerData)
{
	// Class and object state is game thread only.
	check(IsInGameThread());
	// The walk must not add Package dependencies of its own through TObjectPtr reads of the super chain.
	UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED();

	const FName PackageName = Package->GetFName();
	const TArray<FImportExportNode>& Exports = ImportsCheckerData.Exports;
	// Each outer is listed before the objects inside it, and the root of every chain is the package.
	TArray<UObject*> NodeObjects;
	NodeObjects.SetNumZeroed(Exports.Num());
	TSet<const UClass*> VisitedClasses;
	TSet<FName> ClassPackages;
	for (int32 NodeIndex = 0; NodeIndex < Exports.Num(); ++NodeIndex)
	{
		const FImportExportNode& Node = Exports[NodeIndex];
		UObject* Object = nullptr;
		if (Node.ParentId < 0)
		{
			Object = Node.ObjectName == PackageName ? const_cast<UPackage*>(Package) : nullptr;
		}
		else if (Node.ParentId < NodeIndex && NodeObjects[Node.ParentId])
		{
			Object = StaticFindObjectFast(UObject::StaticClass(), NodeObjects[Node.ParentId], Node.ObjectName);
		}
		NodeObjects[NodeIndex] = Object;
		if (!Object || Object == Package || !IsValid(Object))
		{
			continue;
		}
		for (const UClass* Class = Object->GetClass(); Class && !Class->HasAnyClassFlags(CLASS_Native);
			Class = Class->GetSuperClass())
		{
			bool bAlreadyVisited = false;
			VisitedClasses.Add(Class, &bAlreadyVisited);
			if (bAlreadyVisited)
			{
				// Its ancestors were visited with it.
				break;
			}
			const UPackage* ClassPackage = Class->GetPackage();
			if (!IsInMemoryClassPackage(ClassPackage))
			{
				ClassPackages.Add(ClassPackage->GetFName());
			}
		}
	}
	ClassPackages.Remove(PackageName);
	TArray<FName> Result = ClassPackages.Array();
	Algo::Sort(Result, FNameLexicalLess());
	return Result;
}

FIncrementalCookAttachments FIncrementalCookAttachments::Collect(const UPackage* Package,
	const ITargetPlatform* TargetPlatform, FBuildResultDependenciesMap&& InResultDependencies,
	bool bHasSaveResult, TConstArrayView<FName> UntrackedSoftPackageReferences, FGenerationHelper* GenerationHelper,
	bool bGenerated, TArray<FName>&& RuntimeDependencies, bool bOnlyReportedRuntimeDependencies,
	const UE::Cook::FImportsCheckerData& ImportsCheckerData,
	TConstArrayView<UE::SavePackageUtilities::FPreloadDependency> PreloadDependencies,
	TConstArrayView<FReplicatedLogData> InLogMessages)
{
	FIncrementalCookAttachments Result;

	Result.CommitStatus = IPackageWriter::ECommitStatus::NotCommitted;

	if (bHasSaveResult && Package)
	{
		TArray<FCookDependency>& SaveDependencies = InResultDependencies.FindOrAdd(BuildResult::NAME_Save);
		for (FName ClassPackage : GetSavedExportClassChainPackages(Package, ImportsCheckerData))
		{
			SaveDependencies.Add(FCookDependency::TransitiveBuild(ClassPackage));
		}
	}

	TArray<TPair<ELogVerbosity::Type, FString>> Messages;
	Result.Artifacts = FPackageArtifacts::Collect(Package, TargetPlatform, MoveTemp(InResultDependencies),
		bHasSaveResult, UntrackedSoftPackageReferences, GenerationHelper, bGenerated,
		MoveTemp(RuntimeDependencies), bOnlyReportedRuntimeDependencies, &Messages);
	if (!Result.Artifacts.IsValid())
	{
		const FName LoggedPackageName = Package ? Package->GetFName() : FName(NAME_None);
		TStringBuilder<256> LogText;
		LogText << TEXT("Could not collect PackageArtifacts for package '") << LoggedPackageName << TEXT("'");
		JoinMessagesIntoErrorReason(LogText, Messages);

		// INCREMENTALCOOK_TODO: This error occurs due to dependencies on _Verse.
		// Raise Verbosity to Error once that is fixed.
		UE_LOGF(LogCook, Verbose, "%ls", *LogText);
	}

	Result.BuildDefinitions = FBuildDefinitionList::Collect(Package, TargetPlatform);
	Result.ImportsCheckerData = ImportsCheckerData;
	Result.LogMessages = InLogMessages;

	return Result;
}

void FIncrementalCookAttachments::Fetch(TArrayView<FPackageIncrementalCookId> PackageIds,
	const ITargetPlatform* TargetPlatform, ICookedPackageWriter* PackageWriter,
	TConstArrayView<FUtf8StringView> AdditionalAttachmentKeys,
	TFunction<void(FName PackageName, FIncrementalCookAttachments&& Result)>&& Callback)
{
	using namespace UE::TargetDomain;

	if (!TargetPlatform && !GEditorDomainOplog)
	{
		for (const FPackageIncrementalCookId& Id : PackageIds)
		{
			Callback(Id.PackageName, FIncrementalCookAttachments());
		}
		return;
	}

	struct FInProgressResult
	{
		FIncrementalCookAttachments Result;
		EWhereCooked WhereCooked = EWhereCooked::ThisSession;
		int ReceivedAttachmentCount = 0;
	};
	TMap<FName, FInProgressResult> InProgressResults;
	InProgressResults.Reserve(PackageIds.Num());

	TArray<FName> SessionOplogNames;
	TArray<FName> BaseGameOplogNames;
	TArray<FName> EditorDomainNames;
	if (TargetPlatform)
	{
		check(PackageWriter);
		for (const FPackageIncrementalCookId& Id : PackageIds)
		{
			InProgressResults.FindOrAdd(Id.PackageName).WhereCooked = Id.WhereCooked;
			static_assert((int32)EWhereCooked::Count == 4, "Need to update this switch for the new value");
			switch (Id.WhereCooked)
			{
			case EWhereCooked::ThisSession:
				SessionOplogNames.Add(Id.PackageName);
				break;
			case EWhereCooked::BaseGame:
				BaseGameOplogNames.Add(Id.PackageName);
				break;
			case EWhereCooked::ExtraReleaseVersionAssets:
				UE_CALL_ONCE([&]
					{
						UE_LOGF(LogCook, Warning,
							"CookDependency fetch was requested for package %ls with EWhereCooked::ExtraReleaseVersionAssets, which is not handled. "
							"TransitiveBuildDepencies will be missing and false positive incremental skips could result.",
							*Id.PackageName.ToString());
					});
				Callback(Id.PackageName, FIncrementalCookAttachments());
				break;
			case EWhereCooked::PluginDependency:
				// The package is cooked by another plugin's cook, and we do not have access to that cook's oplog.
				UE_CALL_ONCE([&]
					{
						UE_LOGF(LogCook, Warning,
							"CookDependency fetch was requested for package %ls with EWhereCooked::PluginDependency, which is not handled. "
							"TransitiveBuildDepencies will be missing and false positive incremental skips could result.",
							*Id.PackageName.ToString());
					});
				Callback(Id.PackageName, FIncrementalCookAttachments());
				break;
			default:
				UE_CALL_ONCE([&]
					{
						UE_LOGF(LogCook, Warning,
							"CookDependency fetch was requested for package %ls with EWhereCooked value %d, which is not handled. "
							"TransitiveBuildDepencies will be missing and false positive incremental skips could result.",
							*Id.PackageName.ToString(), EnumToUnderlyingType(Id.WhereCooked));
					});
				Callback(Id.PackageName, FIncrementalCookAttachments());
				break;
			}
		}
	}
	else
	{
		for (const FPackageIncrementalCookId& Id : PackageIds)
		{
			// EditorDomainNames are called with AttachmentsForIncrementalSkipAndBuildDependencies
			check(Id.WhereCooked == EWhereCooked::ThisSession);
			InProgressResults.FindOrAdd(Id.PackageName).WhereCooked = EWhereCooked::ThisSession;
			EditorDomainNames.Add(Id.PackageName);
		}
	}

	TArray<FUtf8StringView, TInlineAllocator<5>> IncrementalKeys
	{ PackageArtifactsAttachmentKey, ImportsCheckerAttachmentKey, BuildDefinitionsAttachmentKey,
		LogMessagesAttachmentKey };
	FUtf8StringView AttachmentsForBuildDependenciesArray[] =
	{ PackageArtifactsAttachmentKey, ImportsCheckerAttachmentKey };
	for (FUtf8StringView Key : AdditionalAttachmentKeys)
	{
		IncrementalKeys.AddUnique(Key);
	}
	TArrayView<FUtf8StringView> AttachmentsForIncrementalSkipAndBuildDependencies(IncrementalKeys);
	TArrayView<FUtf8StringView> AttachmentsForBuildDependencies(AttachmentsForBuildDependenciesArray);

	TFunction<void(FName , FUtf8StringView, FCbObject&&)> OnOplogAttachment =
		[PackageWriter, Callback = MoveTemp(Callback), AttachmentsForIncrementalSkipAndBuildDependenciesNum = AttachmentsForIncrementalSkipAndBuildDependencies.Num(),
		AttachmentsForBuildDependenciesNum = AttachmentsForBuildDependencies.Num(),
		InProgressResults = MoveTemp(InProgressResults)]
		(FName PackageName, FUtf8StringView AttachmentKey, FCbObject&& Attachment) mutable
		{
			FInProgressResult& InProgressResult = InProgressResults.FindOrAdd(PackageName);
			InProgressResult.ReceivedAttachmentCount++;
			if (AttachmentKey == PackageArtifactsAttachmentKey)
			{
				if (PackageWriter && InProgressResult.WhereCooked == EWhereCooked::ThisSession)
				{
					InProgressResult.Result.CommitStatus = PackageWriter->GetCommitStatus(PackageName);
				}
				else
				{
					InProgressResult.Result.CommitStatus = Attachment ? IPackageWriter::ECommitStatus::Success
						: IPackageWriter::ECommitStatus::NotCommitted;
				}

				if (LoadFromCompactBinary(MoveTemp(Attachment), InProgressResult.Result.Artifacts))
				{
					InProgressResult.Result.Artifacts.PackageName = PackageName;
				}
			}
			else if (AttachmentKey == BuildDefinitionsAttachmentKey)
			{
				LoadFromCompactBinary(MoveTemp(Attachment), InProgressResult.Result.BuildDefinitions);
			}
			else if (AttachmentKey == ImportsCheckerAttachmentKey)
			{
				LoadFromCompactBinary(Attachment.AsFieldView(), InProgressResult.Result.ImportsCheckerData);
			}
			else if (AttachmentKey == LogMessagesAttachmentKey)
			{
				FLogMessagesArray LogMessagesArray(InProgressResult.Result.LogMessages);
				LoadFromCompactBinary(Attachment.AsFieldView(), LogMessagesArray);
			}
			else if (Attachment)
			{
				InProgressResult.Result.AdditionalAttachments.Add(
					{ FName(AttachmentKey), MoveTemp(Attachment), Artifact::Attachment });
			}

			int32 RequestedAttachmentNum = InProgressResult.WhereCooked == EWhereCooked::ThisSession
				? AttachmentsForIncrementalSkipAndBuildDependenciesNum : AttachmentsForBuildDependenciesNum;
			if (InProgressResult.ReceivedAttachmentCount == RequestedAttachmentNum)
			{
				Callback(PackageName, MoveTemp(InProgressResult.Result));
			}
		};
	

	if (!SessionOplogNames.IsEmpty())
	{
		auto UniqueCallback = [OnOplogAttachment](FName PackageName, FUtf8StringView AttachmentKey, FCbObject&& Attachment)
			{
				OnOplogAttachment(PackageName, AttachmentKey, MoveTemp(Attachment));
			};
		PackageWriter->GetOplogAttachments(SessionOplogNames,
			AttachmentsForIncrementalSkipAndBuildDependencies, MoveTemp(UniqueCallback));
	}
	if (!BaseGameOplogNames.IsEmpty())
	{
		auto UniqueCallback = [OnOplogAttachment](FName PackageName, FUtf8StringView AttachmentKey, FCbObject&& Attachment)
			{
				OnOplogAttachment(PackageName, AttachmentKey, MoveTemp(Attachment));
			};
		PackageWriter->GetBaseGameOplogAttachments(BaseGameOplogNames, AttachmentsForBuildDependencies,
			MoveTemp(UniqueCallback));
	}
	if (!EditorDomainNames.IsEmpty())
	{
		auto UniqueCallback = [OnOplogAttachment](FName PackageName, FUtf8StringView AttachmentKey, FCbObject&& Attachment)
			{
				OnOplogAttachment(PackageName, AttachmentKey, MoveTemp(Attachment));
			};
		GEditorDomainOplog->GetOplogAttachments(EditorDomainNames,
			AttachmentsForIncrementalSkipAndBuildDependencies, MoveTemp(UniqueCallback));
	}
}

namespace TargetDomainDepsCache
{

/**
 * Types whose operator< equivalence is exactly operator==. ConsoleVariable is excluded (< is case-sensitive, == is
 * not), and so is SettingsObject, which collection removes.
 */
static bool IsMergeableType(ECookDependency Type)
{
	switch (Type)
	{
	case ECookDependency::None:
	case ECookDependency::File:
	case ECookDependency::NativeClass:
	case ECookDependency::Function:
	case ECookDependency::TransitiveBuild:
	case ECookDependency::Package:
	case ECookDependency::Config:
	case ECookDependency::AssetRegistryQuery:
	case ECookDependency::RedirectionTarget:
		return true;
	default:
		return false;
	}
}

/** Given A == B, whether everything but their values also serializes identically; operator== ignores case. */
static bool HasIdenticalIdentity(const FCookDependency& A, const FCookDependency& B)
{
	switch (A.GetType())
	{
	case ECookDependency::None:
		return true;
	case ECookDependency::File:
		return A.GetFileName().Equals(B.GetFileName(), ESearchCase::CaseSensitive);
	case ECookDependency::NativeClass:
		return A.GetClassPath().Equals(B.GetClassPath(), ESearchCase::CaseSensitive);
	case ECookDependency::Function:
	{
		// operator== compared the argument bytes, but only when both have a contiguous view.
		FMemoryView ArgsViewA;
		FMemoryView ArgsViewB;
		return A.GetFunctionArgs().TryGetRangeView(ArgsViewA) && B.GetFunctionArgs().TryGetRangeView(ArgsViewB)
			&& A.GetFunctionName().IsEqual(B.GetFunctionName(), ENameCase::CaseSensitive);
	}
	case ECookDependency::TransitiveBuild:
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		const bool bSameRuntimeFlag = A.IsAlsoAddRuntimeDependency() == B.IsAlsoAddRuntimeDependency();
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		return bSameRuntimeFlag && A.GetPackageName().IsEqual(B.GetPackageName(), ENameCase::CaseSensitive);
	}
	case ECookDependency::Package:
	case ECookDependency::RedirectionTarget:
		return A.GetPackageName().IsEqual(B.GetPackageName(), ENameCase::CaseSensitive);
	case ECookDependency::Config:
		// operator== compares every field, and the name fields are case-insensitive comparison ids.
		return true;
	default:
		// AssetRegistryQuery filters compare names and tag values case-insensitively; not worth an exact compare.
		return false;
	}
}

/** operator==; the package-name types compare FName ids instead of FName::Compare's string compare. */
static bool AreEqualDependencies(const FCookDependency& A, const FCookDependency& B)
{
	if (A.GetType() != B.GetType())
	{
		return false;
	}
	switch (A.GetType())
	{
	case ECookDependency::TransitiveBuild:
	case ECookDependency::Package:
	case ECookDependency::RedirectionTarget:
		return A.GetPackageName() == B.GetPackageName();
	default:
		return A == B;
	}
}

/** How the save BuildDependencySet is assembled from the save-only and load dependency lists. */
struct FSaveMergePlan
{
	/** Source of each element: >= 0 is an index into the save-only list, < 0 is ~(index into the load list). */
	TArray<int32, TInlineAllocator<512>> Sources;
	/**
	 * (element index, load index) of each Config tie whose two values differ. The save key pass leaves the value of an
	 * empty-valued Config dependency unwritten, so the kept element's value can survive; see ResolveUnsetTieValues.
	 */
	TArray<TPair<int32, int32>, TInlineAllocator<16>> StaleValueTies;
};

static bool IsStrictlyIncreasing(TConstArrayView<FCookDependency> Dependencies)
{
	for (int32 Index = 1; Index < Dependencies.Num(); ++Index)
	{
		if (!(Dependencies[Index - 1] < Dependencies[Index]))
		{
			return false;
		}
	}
	return true;
}

/**
 * Plans a linear merge of the sorted, deduplicated SaveOnly and Load lists that produces exactly what Append +
 * Algo::Sort + Algo::Unique produces: both inputs strictly increasing, tied pairs identical except in value. Returns
 * false if that cannot be proven; the caller then sorts.
 */
static bool TryPlanSaveMerge(TConstArrayView<FCookDependency> SaveOnly, TConstArrayView<FCookDependency> Load,
	FSaveMergePlan& OutPlan)
{
	// The proof needs each input strictly increasing. The load key pass can change an identity after the sort
	// (FCookDependency::UpdateHash sets FARFilter::bIncludeOnlyOnDiskAssets), so check rather than assume.
	if (!IsStrictlyIncreasing(SaveOnly) || !IsStrictlyIncreasing(Load))
	{
		return false;
	}
	OutPlan.Sources.Reset(SaveOnly.Num() + Load.Num());
	OutPlan.StaleValueTies.Reset();
	int32 SaveIndex = 0;
	int32 LoadIndex = 0;
	while (SaveIndex < SaveOnly.Num() && LoadIndex < Load.Num())
	{
		const FCookDependency& SaveDependency = SaveOnly[SaveIndex];
		const FCookDependency& LoadDependency = Load[LoadIndex];
		if (!IsMergeableType(SaveDependency.GetType()) || !IsMergeableType(LoadDependency.GetType()))
		{
			return false;
		}
		if (AreEqualDependencies(SaveDependency, LoadDependency))
		{
			if (!HasIdenticalIdentity(SaveDependency, LoadDependency))
			{
				return false;
			}
			if (SaveDependency.GetType() == ECookDependency::Config
				&& FMemory::Memcmp(SaveDependency.GetRawValue(), LoadDependency.GetRawValue(),
					FCookDependency::ValueSizeInBytes) != 0)
			{
				OutPlan.StaleValueTies.Emplace(OutPlan.Sources.Num(), LoadIndex);
			}
			OutPlan.Sources.Add(SaveIndex++);
			++LoadIndex;
		}
		else if (LoadDependency < SaveDependency)
		{
			OutPlan.Sources.Add(~LoadIndex++);
		}
		else
		{
			OutPlan.Sources.Add(SaveIndex++);
		}
	}
	for (; SaveIndex < SaveOnly.Num(); ++SaveIndex)
	{
		if (!IsMergeableType(SaveOnly[SaveIndex].GetType()))
		{
			return false;
		}
		OutPlan.Sources.Add(SaveIndex);
	}
	for (; LoadIndex < Load.Num(); ++LoadIndex)
	{
		if (!IsMergeableType(Load[LoadIndex].GetType()))
		{
			return false;
		}
		OutPlan.Sources.Add(~LoadIndex);
	}
	return true;
}

/**
 * Gives each tied Config dependency the save key pass left unwritten the value of the element Append + Algo::Sort +
 * Algo::Unique would have kept, found by repeating the sort on copies tagged by origin.
 */
static void ResolveUnsetTieValues(TArray<FCookDependency>& Dependencies, const FSaveMergePlan& Plan,
	TConstArrayView<FCookDependency> Load, TConstArrayView<int32> UnsetConfigIndices)
{
	TArray<TPair<int32, int32>, TInlineAllocator<16>> UnsetTies;
	for (const TPair<int32, int32>& Tie : Plan.StaleValueTies)
	{
		if (Algo::BinarySearch(UnsetConfigIndices, Tie.Key) != INDEX_NONE)
		{
			UnsetTies.Add(Tie);
		}
	}
	if (UnsetTies.IsEmpty())
	{
		return;
	}

	FBlake3Hash::ByteArray LoadTagBytes = {};
	LoadTagBytes[0] = 1;
	const FBlake3Hash LoadTag(LoadTagBytes);
	TArray<FCookDependency> Resorted;
	Resorted.Reserve(Dependencies.Num() + Load.Num());
	for (int32 Index = 0; Index < Plan.Sources.Num(); ++Index)
	{
		if (Plan.Sources[Index] >= 0)
		{
			Resorted.Add_GetRef(Dependencies[Index]).SetValue(FBlake3Hash::Zero);
		}
	}
	for (const FCookDependency& LoadDependency : Load)
	{
		Resorted.Add_GetRef(LoadDependency).SetValue(LoadTag);
	}
	SortDependenciesForStorage(Resorted);

	for (const TPair<int32, int32>& Tie : UnsetTies)
	{
		FCookDependency& Kept = Dependencies[Tie.Key];
		const int32 FirstIndex = Resorted.IndexOfByPredicate(
			[&Kept](const FCookDependency& Candidate) { return Candidate == Kept; });
		if (FirstIndex != INDEX_NONE && Resorted[FirstIndex].GetHashValue() == LoadTag)
		{
			Kept.SetValue(Load[Tie.Value].GetHashValue());
		}
	}
}

} // namespace TargetDomainDepsCache

FPackageArtifacts FPackageArtifacts::Collect(const UPackage* Package, const ITargetPlatform* TargetPlatform,
	FBuildResultDependenciesMap&& InResultDependencies, bool bHasSaveResult,
	TConstArrayView<FName> UntrackedSoftPackageReferences, FGenerationHelper* GenerationHelper, bool bGenerated,
	TArray<FName>&& InRuntimeDependencies, bool bOnlyReportedRuntimeDependencies,
	TArray<TPair<ELogVerbosity::Type, FString>>* OutMessages)
{
	if (!Package)
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("Invalid null package."));
		return FPackageArtifacts();
	}
	IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
	if (!AssetRegistry)
	{
		if (OutMessages) OutMessages->Emplace(ELogVerbosity::Error, TEXT("AssetRegistry is unavailable."));
		return FPackageArtifacts();
	}
	FName PackageName = Package->GetFName();

	// If requested, append AssetRegistry dependencies as runtime dependencies, only for non-generated packages.
	// The equivalent for generated packages comes from the generator's ICookPackageSplitter functions and this
	// function receives them via InRuntimeDependencies.
	if (!bGenerated && !bOnlyReportedRuntimeDependencies)
	{
		TArray<FName> AssetDependencies;
		AssetRegistry->GetDependencies(PackageName, AssetDependencies,
			UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Game);
		InRuntimeDependencies.Append(MoveTemp(AssetDependencies));
	}

	// Collect the save's BuildDependencies, and pass in our runtimedependencies for read/write.
	if (!FBuildDependencySet::TryCollectInternal(InResultDependencies, InRuntimeDependencies, OutMessages,
		BuildResult::NAME_Save, Package, TargetPlatform, UntrackedSoftPackageReferences, GenerationHelper, bGenerated))
	{
		return FPackageArtifacts();
	}
	// Sort and remove duplicates in the results from TryCollectInternal.
	for (TPair<FName, TArray<FCookDependency>>& BuildResultPair : InResultDependencies)
	{
		TArray<FCookDependency>& ResultDependencies = BuildResultPair.Value;
		SortDependenciesForStorage(ResultDependencies);
		ResultDependencies.SetNum(Algo::Unique(ResultDependencies));
	}

	FPackageArtifacts Result;
	Result.PackageName = PackageName;
	Result.bHasSaveResults = bHasSaveResult;
	TOptional<FAssetPackageData> AssetPackageData = AssetRegistry->GetAssetPackageDataCopy(PackageName);
	Result.StoredPackageSavedHash = AssetPackageData ? AssetPackageData->GetPackageSavedHash() : FIoHash();
	Result.IoStoreChunkId = CreatePackageDataChunkId(FPackageId::FromName(PackageName));

	// Store input+collected RuntimeDependencies on the result
	SortPackageNamesForStorage(InRuntimeDependencies);
	InRuntimeDependencies.SetNum(Algo::Unique(InRuntimeDependencies), EAllowShrinking::Yes);
	Result.RuntimeDependencies = MoveTemp(InRuntimeDependencies);

	// Store the collected LoadBuildDependencies on the result
	TArray<FCookDependency>& LoadDependencies = InResultDependencies.FindOrAdd(BuildResult::NAME_Load);
	Result.LoadBuildDependencies.SetName(BuildResult::NAME_Load);
	Result.LoadBuildDependencies.SetNormalizedDependencies(MoveTemp(LoadDependencies));
		Result.LoadBuildDependencies.TryCalculateCurrentKey(PackageName, TargetPlatform,
			nullptr /* GenerationHelper */, true /* bUpdateValues */, nullptr /* OutMessages */);
		Result.LoadBuildDependencies.StoreCurrentKey();
		Result.LoadBuildDependencies.SetValid(true);

	// Copy LoadBuildDependencies onto SaveBuildDependencies
	// TODO: Add a transitive builddependency from SaveBuildDependencies to LoadBuildDependencies rather than duplicating.
	TArray<FCookDependency>& SaveDependencies = InResultDependencies.FindOrAdd(BuildResult::NAME_Save);
	TargetDomainDepsCache::FSaveMergePlan MergePlan;
	const bool bMerged = TargetDomainDepsCache::ShouldUseCaches() && TargetDomainDepsCache::TryPlanSaveMerge(
		SaveDependencies, Result.LoadBuildDependencies.GetDependencies(), MergePlan);
	if (bMerged)
	{
		TConstArrayView<FCookDependency> LoadDependencyView = Result.LoadBuildDependencies.GetDependencies();
		TArray<FCookDependency> MergedDependencies;
		MergedDependencies.Reserve(MergePlan.Sources.Num());
		for (int32 Source : MergePlan.Sources)
		{
			if (Source >= 0)
			{
				MergedDependencies.Add(MoveTemp(SaveDependencies[Source]));
			}
			else
			{
				MergedDependencies.Add(LoadDependencyView[~Source]);
			}
		}
		SaveDependencies = MoveTemp(MergedDependencies);
	}
	else
	{
		SaveDependencies.Append(Result.LoadBuildDependencies.GetDependencies());
		SortDependenciesForStorage(SaveDependencies);
		SaveDependencies.SetNum(Algo::Unique(SaveDependencies), EAllowShrinking::Yes);
	}

	// Store the collected SaveDependencies on the result
	Result.SaveBuildDependencies.SetName(BuildResult::NAME_Save);
	Result.SaveBuildDependencies.SetNormalizedDependencies(MoveTemp(SaveDependencies));
	const bool bTrackUnsetConfig = bMerged && !MergePlan.StaleValueTies.IsEmpty();
	TArray<int32> UnsetConfigIndices;
	FBuildDependencySet::ECurrentKeyResult CurrentKeyResult =
		Result.SaveBuildDependencies.TryCalculateCurrentKeyInternal(PackageName, TargetPlatform, GenerationHelper,
			true /* bUpdateValues */, OutMessages, bTrackUnsetConfig ? &UnsetConfigIndices : nullptr);
	if (bTrackUnsetConfig && CurrentKeyResult != FBuildDependencySet::ECurrentKeyResult::Error
		&& !UnsetConfigIndices.IsEmpty())
	{
		TargetDomainDepsCache::ResolveUnsetTieValues(Result.SaveBuildDependencies.Dependencies, MergePlan,
			Result.LoadBuildDependencies.GetDependencies(), UnsetConfigIndices);
	}
	if (CurrentKeyResult == FBuildDependencySet::ECurrentKeyResult::Error)
	{
		return FPackageArtifacts();
	}
	Result.SaveBuildDependencies.StoreCurrentKey();
	Result.SaveBuildDependencies.SetValid(true);
	Result.bValid = true;

	return Result;
}

} // namespace UE::Cook

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Cook::PackageArtifactsTests
{

/** A compiled blueprint of ParentClass in a new transient package. Null if the editor cannot create one. */
static UBlueprint* CreateTestBlueprint(const TCHAR* PackageName, const TCHAR* BlueprintName, UClass* ParentClass)
{
	UPackage* Package = CreatePackage(PackageName);
	Package->SetFlags(RF_Transient);
	UBlueprintFactory* Factory = NewObject<UBlueprintFactory>();
	Factory->ParentClass = ParentClass;
	Factory->bSkipClassPicker = true;
	return Cast<UBlueprint>(Factory->FactoryCreateNew(UBlueprint::StaticClass(), Package, BlueprintName,
		RF_Public | RF_Standalone | RF_Transient, nullptr, GWarn));
}

static FCookDependency WithValue(FCookDependency Dependency, const FBlake3Hash& Value)
{
	Dependency.SetValue(Value);
	return Dependency;
}

static void AddExport(FImportsCheckerData& Data, FName ObjectName, int32 ParentId)
{
	FImportExportNode& Node = Data.Exports.AddDefaulted_GetRef();
	Node.ObjectName = ObjectName;
	Node.ParentId = ParentId;
}

} // namespace UE::Cook::PackageArtifactsTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookPackageArtifactsStorageSortTest,
	"System.Core.Cooker.PackageArtifacts.StorageSort",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCookPackageArtifactsStorageSortTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cook;

	const FName Upper(TEXT("/Game/CookerTest/Bar"));
	const FName Lower(TEXT("/game/cookertest/bar"));
	const FName Other(TEXT("/Game/CookerTest/Baz"));
	if (Upper.IsEqual(Lower, ENameCase::CaseSensitive))
	{
		AddInfo(TEXT("FName does not preserve case in this build; spelling tie-breaks are not testable."));
		return true;
	}

	TestTrue(TEXT("Upper-case spelling sorts first"), IsExactSpellingLess(Upper, Lower));
	TestFalse(TEXT("Lower-case spelling does not sort first"), IsExactSpellingLess(Lower, Upper));
	TestFalse(TEXT("A spelling is not less than itself"), IsExactSpellingLess(Upper, Upper));
	TestTrue(TEXT("Different names use FName order"), IsPackageNameLessForStorage(Upper, Other));
	TestTrue(TEXT("Case variants use spelling order"), IsPackageNameLessForStorage(Upper, Lower));

	// Whatever the collection order, Sort + Unique keeps the same spelling.
	for (TArray<FName> Names : { TArray<FName>{ Lower, Other, Upper }, TArray<FName>{ Upper, Other, Lower } })
	{
		SortPackageNamesForStorage(Names);
		Names.SetNum(Algo::Unique(Names));
		TestEqual(TEXT("Case variants are duplicates"), Names.Num(), 2);
		TestTrue(TEXT("The exact-sorted-first spelling is kept"), Names[0].IsEqual(Upper, ENameCase::CaseSensitive));
		TestEqual(TEXT("Other names keep FName order"), Names[1], Other);
	}

	auto CheckDependencies = [this, &Upper](TArray<FCookDependency> Dependencies)
		{
			SortDependenciesForStorage(Dependencies);
			Dependencies.SetNum(Algo::Unique(Dependencies));
			if (!TestEqual(TEXT("Case variants are duplicates per type"), Dependencies.Num(), 3))
			{
				return;
			}
			TestTrue(TEXT("Types keep operator< order"), Dependencies[0].GetType() == ECookDependency::File
				&& Dependencies[1].GetType() == ECookDependency::Package
				&& Dependencies[2].GetType() == ECookDependency::RedirectionTarget);
			TestTrue(TEXT("Package keeps the exact-sorted-first spelling"),
				Dependencies[1].GetPackageName().IsEqual(Upper, ENameCase::CaseSensitive));
			TestTrue(TEXT("RedirectionTarget keeps the exact-sorted-first spelling"),
				Dependencies[2].GetPackageName().IsEqual(Upper, ENameCase::CaseSensitive));
		};
	CheckDependencies({ FCookDependency::Package(Lower), FCookDependency::RedirectionTarget(Lower),
		FCookDependency::File(TEXT("Readme.txt")), FCookDependency::Package(Upper),
		FCookDependency::RedirectionTarget(Upper) });
	CheckDependencies({ FCookDependency::RedirectionTarget(Upper), FCookDependency::Package(Upper),
		FCookDependency::RedirectionTarget(Lower), FCookDependency::File(TEXT("Readme.txt")),
		FCookDependency::Package(Lower) });

	// The RedirectionTargets set keeps the exact-sorted-first spelling in either add order.
	for (TArray<FName> Order : { TArray<FName>{ Lower, Upper }, TArray<FName>{ Upper, Lower } })
	{
		TSet<FName> Targets;
		for (FName Name : Order)
		{
			AddPackageNameForStorage(Targets, Name);
		}
		TestEqual(TEXT("Set holds one spelling"), Targets.Num(), 1);
		for (FName Name : Targets)
		{
			TestTrue(TEXT("Set keeps the exact-sorted-first spelling"), Name.IsEqual(Upper, ENameCase::CaseSensitive));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookPackageArtifactsSaveMergeTest,
	"System.Core.Cooker.PackageArtifacts.SaveMerge",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCookPackageArtifactsSaveMergeTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cook;
	using namespace UE::Cook::PackageArtifactsTests;
	using namespace UE::Cook::TargetDomainDepsCache;

	const FBlake3Hash ValueA = FBlake3::HashBuffer("A", 1);
	const FBlake3Hash ValueB = FBlake3::HashBuffer("B", 1);
	const FName PackageA(TEXT("/Game/CookerTest/A"));
	const FName PackageB(TEXT("/Game/CookerTest/B"));
	const FName PackageC(TEXT("/Game/CookerTest/C"));
	const FName ConfigFile(TEXT("Engine"));
	const FName ConfigSection(TEXT("/Script/CookerTest.Settings"));
	const FCookDependency ConfigA = FCookDependency::Config(ConfigFile, ConfigSection, TEXT("KeyA"));
	const FCookDependency ConfigB = FCookDependency::Config(ConfigFile, ConfigSection, TEXT("KeyB"));

	// Save-only dependencies have no values yet; load dependencies have the values the load key pass wrote.
	TArray<FCookDependency> SaveOnly = { FCookDependency::File(TEXT("Alpha.txt")), FCookDependency::Package(PackageA),
		FCookDependency::Package(PackageC), ConfigA };
	TArray<FCookDependency> Load = { WithValue(FCookDependency::Package(PackageA), ValueA),
		WithValue(FCookDependency::Package(PackageB), ValueB), WithValue(ConfigA, ValueA), WithValue(ConfigB, ValueB) };
	SortDependenciesForStorage(SaveOnly);
	SortDependenciesForStorage(Load);
	TestTrue(TEXT("Sorted unique inputs are strictly increasing"),
		IsStrictlyIncreasing(SaveOnly) && IsStrictlyIncreasing(Load));

	FSaveMergePlan Plan;
	if (!TestTrue(TEXT("Mergeable inputs produce a plan"), TryPlanSaveMerge(SaveOnly, Load, Plan)))
	{
		return false;
	}
	TArray<FCookDependency> Merged;
	for (int32 Source : Plan.Sources)
	{
		Merged.Add(Source >= 0 ? SaveOnly[Source] : Load[~Source]);
	}
	TArray<FCookDependency> Reference = SaveOnly;
	Reference.Append(Load);
	SortDependenciesForStorage(Reference);
	Reference.SetNum(Algo::Unique(Reference));
	if (TestEqual(TEXT("Merge has the elements of Append + Sort + Unique"), Merged.Num(), Reference.Num()))
	{
		for (int32 Index = 0; Index < Merged.Num(); ++Index)
		{
			TestTrue(TEXT("Merge lists the elements in sorted order"), Merged[Index] == Reference[Index]);
		}
	}
	const int32 TiedPackageIndex = Merged.IndexOfByPredicate(
		[&PackageA](const FCookDependency& Dependency) { return Dependency == FCookDependency::Package(PackageA); });
	const int32 TiedConfigIndex = Merged.IndexOfByPredicate(
		[&ConfigA](const FCookDependency& Dependency) { return Dependency == ConfigA; });
	TestTrue(TEXT("Ties keep the save-only element"), TiedPackageIndex != INDEX_NONE
		&& Plan.Sources[TiedPackageIndex] >= 0 && TiedConfigIndex != INDEX_NONE && Plan.Sources[TiedConfigIndex] >= 0);
	if (TestEqual(TEXT("Only Config ties with different values are stale ties"), Plan.StaleValueTies.Num(), 1))
	{
		TestEqual(TEXT("Stale tie element index"), Plan.StaleValueTies[0].Key, TiedConfigIndex);
		TestEqual(TEXT("Stale tie load index"), Plan.StaleValueTies[0].Value, Load.IndexOfByKey(ConfigA));
	}

	// Fallbacks: unsorted input, a type whose < and == disagree, and a case-variant tie.
	TArray<FCookDependency> Unsorted = { FCookDependency::Package(PackageC), FCookDependency::Package(PackageA) };
	TestFalse(TEXT("Unsorted input falls back"), TryPlanSaveMerge(Unsorted, Load, Plan));
	TArray<FCookDependency> WithConsoleVariable = { FCookDependency::ConsoleVariable(TEXT("r.CookerTest")) };
	TestFalse(TEXT("ConsoleVariable falls back"), TryPlanSaveMerge(SaveOnly, WithConsoleVariable, Plan));
	const FName PackageALower(TEXT("/game/cookertest/a"));
	if (!PackageALower.IsEqual(PackageA, ENameCase::CaseSensitive))
	{
		TArray<FCookDependency> Variant = { FCookDependency::Package(PackageALower) };
		TestFalse(TEXT("A tie of case variants falls back"), TryPlanSaveMerge(Variant, Load, Plan));
	}
	TestTrue(TEXT("Empty save-only list merges"), TryPlanSaveMerge(TConstArrayView<FCookDependency>(), Load, Plan));
	TestEqual(TEXT("Empty save-only list yields the load list"), Plan.Sources.Num(), Load.Num());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookPackageArtifactsRuleCachePureTest,
	"System.Core.Cooker.PackageArtifacts.RuleCache.PureLookups",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCookPackageArtifactsRuleCachePureTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cook;

	const FName Upper(TEXT("/Game/CookerTest/Bar"));
	const FName Lower(TEXT("/game/cookertest/bar"));
	if (!Upper.IsEqual(Lower, ENameCase::CaseSensitive))
	{
		TestTrue(TEXT("Exact-name keys differ by case"), GetExactNameKey(Upper) != GetExactNameKey(Lower));
	}
	TestTrue(TEXT("Exact-name keys differ by number"), GetExactNameKey(FName(TEXT("/Game/CookerTest/Bar"), 1))
		!= GetExactNameKey(FName(TEXT("/Game/CookerTest/Bar"), 2)));

	FPackageRuleCache Cache;
	for (const TCHAR* Name : { TEXT("/Script/Engine"), TEXT("/Temp/CookerTest/Pkg"), TEXT("/Memory/CookerTest"),
		TEXT("/Engine/Transient"), TEXT("/Game/CookerTest/Map"), TEXT("/Game/CookerTest/Map/_Generated_/Cell"),
		TEXT("NotAPackage") })
	{
		const FName PackageName(Name);
		const EPackageMountPoint Expected = GetPackageMountPoint(PackageName);
		const EPackageMountPoint FirstLookup = Cache.GetMountPoint(PackageName);
		TestTrue(*FString::Printf(TEXT("%s: cached mount point matches uncached"), Name), FirstLookup == Expected);
		TestTrue(*FString::Printf(TEXT("%s: cached mount point is stable"), Name), Cache.GetMountPoint(PackageName) == FirstLookup);
		TestTrue(*FString::Printf(TEXT("%s: GetPackageMountPoint agrees with and without the cache"), Name),
			GetPackageMountPoint(PackageName, &Cache) == Expected && GetPackageMountPoint(PackageName, nullptr) == Expected);
	}

	const FCookDependency Cached = Cache.GetObjectRedirectDependency(Upper);
	TestTrue(TEXT("Cached object-redirect dependency is stable"), Cached == Cache.GetObjectRedirectDependency(Upper));
	TestTrue(TEXT("Cached object-redirect dependency equals the uncached one"),
		Cached == CreateObjectRedirectDependency(Upper) && Cached == GetObjectRedirectDependency(Upper, nullptr)
		&& Cached == GetObjectRedirectDependency(Upper, &Cache));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookPackageArtifactsRuleCacheExistsTest,
	"System.Core.Cooker.PackageArtifacts.RuleCache.ExistsOnDisk",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCookPackageArtifactsRuleCacheExistsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cook;

	IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
	if (!AssetRegistry)
	{
		AddInfo(TEXT("No AssetRegistry; skipped."));
		return true;
	}
	FPackageRuleCache Cache;
	const FName Missing(TEXT("/Game/CookerTest/CookPackageArtifactsTest_DoesNotExist"));
	FName Spelling;
	TestFalse(TEXT("Missing package"), Cache.DoesPackageExistOnDisk(*AssetRegistry, Missing));
	TestFalse(TEXT("Missing package, cached"), Cache.DoesPackageExistOnDisk(*AssetRegistry, Missing, &Spelling));
	TestTrue(TEXT("Missing package has no spelling"), Spelling.IsNone());
	FName Name = Missing;
	TestFalse(TEXT("Missing package does not canonicalize"),
		DoesPackageExistOnDiskCanonicalizeCase(*AssetRegistry, Name, &Cache));
	TestEqual(TEXT("Missing package keeps its spelling"), Name, Missing);
	TestEqual(TEXT("Missing package keeps its spelling, uncached"),
		CanonicalizePackageNameCase(*AssetRegistry, Missing, nullptr), Missing);

	// A package the registry knows is renamed to its on-disk spelling, cached or not.
	const FName Exact(TEXT("/Engine/EngineMaterials/DefaultMaterial"));
	const FName Variant(TEXT("/engine/enginematerials/defaultmaterial"));
	if (!AssetRegistry->DoesPackageExistOnDisk(Exact) || Variant.IsEqual(Exact, ENameCase::CaseSensitive))
	{
		AddInfo(TEXT("DefaultMaterial not in the AssetRegistry or FName not case-preserving; spelling checks skipped."));
	}
	else
	{
		TestTrue(TEXT("Cached canonicalization"),
			CanonicalizePackageNameCase(*AssetRegistry, Variant, &Cache).IsEqual(Exact, ENameCase::CaseSensitive));
		TestTrue(TEXT("Uncached canonicalization"),
			CanonicalizePackageNameCase(*AssetRegistry, Variant, nullptr).IsEqual(Exact, ENameCase::CaseSensitive));
		// An entry recorded without the spelling is upgraded when the spelling is asked for.
		FPackageRuleCache Upgraded;
		TestTrue(TEXT("Exists, no spelling asked"), Upgraded.DoesPackageExistOnDisk(*AssetRegistry, Variant));
		TestTrue(TEXT("Exists, spelling asked"), Upgraded.DoesPackageExistOnDisk(*AssetRegistry, Variant, &Spelling));
		TestTrue(TEXT("Upgraded entry has the spelling"), Spelling.IsEqual(Exact, ENameCase::CaseSensitive));
	}

	// A state change resets the existence cache; results are the same after a fresh query.
	TargetDomainDepsCache::BumpStateEpoch();
	TestFalse(TEXT("Missing package after a state change"), Cache.DoesPackageExistOnDisk(*AssetRegistry, Missing));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookPackageArtifactsClassChainTest,
	"System.Core.Cooker.PackageArtifacts.ClassChainDependencies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCookPackageArtifactsClassChainTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cook;
	using namespace UE::Cook::PackageArtifactsTests;

	UBlueprint* ParentBlueprint = CreateTestBlueprint(TEXT("/Temp/CookPackageArtifactsTest/ParentBP"), TEXT("ParentBP"),
		AActor::StaticClass());
	if (!ParentBlueprint || !ParentBlueprint->GeneratedClass)
	{
		AddError(TEXT("Could not create a blueprint of AActor."));
		return false;
	}
	UBlueprint* ChildBlueprint = CreateTestBlueprint(TEXT("/Temp/CookPackageArtifactsTest/ChildBP"), TEXT("ChildBP"),
		ParentBlueprint->GeneratedClass);
	if (!ChildBlueprint || !ChildBlueprint->GeneratedClass)
	{
		AddError(TEXT("Could not create a child blueprint."));
		return false;
	}
	const FName ParentPackageName = ParentBlueprint->GetPackage()->GetFName();
	const FName ChildPackageName = ChildBlueprint->GetPackage()->GetFName();

	// Saved exports: an instance of the child class and a native object. The class chain of the instance is recorded,
	// in lexical order; the native object contributes nothing.
	UPackage* InstancePackage = CreatePackage(TEXT("/Temp/CookPackageArtifactsTest/Instances"));
	InstancePackage->SetFlags(RF_Transient);
	UObject* Instance = NewObject<UObject>(InstancePackage, ChildBlueprint->GeneratedClass, TEXT("ChildInstance"),
		RF_Transient);
	UObject* NativeInstance = NewObject<UObjectRedirector>(InstancePackage, TEXT("NativeInstance"), RF_Transient);
	FImportsCheckerData Exports;
	AddExport(Exports, InstancePackage->GetFName(), -1);
	AddExport(Exports, Instance->GetFName(), 0);
	AddExport(Exports, NativeInstance->GetFName(), 0);
	TArray<FName> ClassPackages = GetSavedExportClassChainPackages(InstancePackage, Exports);
	if (TestEqual(TEXT("Both blueprint packages are recorded"), ClassPackages.Num(), 2))
	{
		TestEqual(TEXT("Child package first"), ClassPackages[0], ChildPackageName);
		TestEqual(TEXT("Parent package second"), ClassPackages[1], ParentPackageName);
	}

	// Only listed exports count.
	FImportsCheckerData PackageOnly;
	AddExport(PackageOnly, InstancePackage->GetFName(), -1);
	TestEqual(TEXT("No exports, no class packages"),
		GetSavedExportClassChainPackages(InstancePackage, PackageOnly).Num(), 0);

	// The saving package itself is excluded: the child class default object depends only on the parent's package.
	FImportsCheckerData ChildExports;
	AddExport(ChildExports, ChildPackageName, -1);
	AddExport(ChildExports, ChildBlueprint->GeneratedClass->GetDefaultObject()->GetFName(), 0);
	ClassPackages = GetSavedExportClassChainPackages(ChildBlueprint->GetPackage(), ChildExports);
	TestTrue(TEXT("Own package excluded, parent package recorded"),
		ClassPackages.Num() == 1 && ClassPackages[0] == ParentPackageName);

	// A class in a package generated in memory, such as a Verse package, is skipped, and its ancestors still count.
	UPackage* ChildPackage = ChildBlueprint->GetPackage();
	const bool bChildWasNewlyCreated = ChildPackage->HasAnyPackageFlags(PKG_NewlyCreated);
	ChildPackage->SetPackageFlags(PKG_NewlyCreated);
	ClassPackages = GetSavedExportClassChainPackages(InstancePackage, Exports);
	if (!bChildWasNewlyCreated)
	{
		ChildPackage->ClearPackageFlags(PKG_NewlyCreated);
	}
	TestTrue(TEXT("In-memory class package skipped, parent package recorded"),
		ClassPackages.Num() == 1 && ClassPackages[0] == ParentPackageName);

	// Blueprint compile dependencies: the child's package depends on the parent's; a blueprint of a native class
	// declares nothing.
	TArray<FCookDependency> ChildDependencies;
	AddBlueprintCompileDependencies(ChildBlueprint->GetPackage(), ChildDependencies);
	TestTrue(TEXT("Child declares the parent package"),
		ChildDependencies.Contains(FCookDependency::Package(ParentPackageName)));
	TestFalse(TEXT("Child does not declare itself"),
		ChildDependencies.Contains(FCookDependency::Package(ChildPackageName)));
	TArray<FCookDependency> ParentDependencies;
	AddBlueprintCompileDependencies(ParentBlueprint->GetPackage(), ParentDependencies);
	TestEqual(TEXT("Native parent declares nothing"), ParentDependencies.Num(), 0);

	// The declared dependencies come from the graphs, not from UBlueprint::CachedDependencies, which is left as it
	// was: a stale cache flagged up to date adds nothing, and an out-of-date cache is neither filled nor flagged.
	UBlueprint* StaleBlueprint = CreateTestBlueprint(TEXT("/Temp/CookPackageArtifactsTest/StaleBP"), TEXT("StaleBP"),
		AActor::StaticClass());
	if (TestNotNull(TEXT("Stale dependency blueprint"), StaleBlueprint))
	{
		const TSet<TWeakObjectPtr<UBlueprint>> SavedCachedDependencies = ChildBlueprint->CachedDependencies;
		const bool bSavedCachedDependenciesUpToDate = ChildBlueprint->bCachedDependenciesUpToDate;

		ChildBlueprint->CachedDependencies.Reset();
		ChildBlueprint->CachedDependencies.Add(MakeWeakObjectPtr(StaleBlueprint));
		ChildBlueprint->bCachedDependenciesUpToDate = true;
		TArray<FCookDependency> StaleCacheDependencies;
		AddBlueprintCompileDependencies(ChildBlueprint->GetPackage(), StaleCacheDependencies);
		TestTrue(TEXT("A stale cache does not change the declared dependencies"),
			StaleCacheDependencies == ChildDependencies);
		TestTrue(TEXT("A stale cache is left as it was"), ChildBlueprint->CachedDependencies.Num() == 1
			&& ChildBlueprint->CachedDependencies.Contains(MakeWeakObjectPtr(StaleBlueprint)));

		ChildBlueprint->CachedDependencies.Reset();
		ChildBlueprint->bCachedDependenciesUpToDate = false;
		TArray<FCookDependency> OutOfDateCacheDependencies;
		AddBlueprintCompileDependencies(ChildBlueprint->GetPackage(), OutOfDateCacheDependencies);
		TestTrue(TEXT("An out-of-date cache does not change the declared dependencies"),
			OutOfDateCacheDependencies == ChildDependencies);
		TestTrue(TEXT("An out-of-date cache is neither filled nor flagged"),
			ChildBlueprint->CachedDependencies.IsEmpty() && !ChildBlueprint->bCachedDependenciesUpToDate);

		ChildBlueprint->CachedDependencies = SavedCachedDependencies;
		ChildBlueprint->bCachedDependenciesUpToDate = bSavedCachedDependenciesUpToDate;
	}

	Instance->MarkAsGarbage();
	NativeInstance->MarkAsGarbage();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCookPackageArtifactsLevelScriptBlueprintTest,
	"System.Core.Cooker.PackageArtifacts.LevelScriptBlueprintDependencies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCookPackageArtifactsLevelScriptBlueprintTest::RunTest(const FString& Parameters)
{
	using namespace UE::Cook;
	using namespace UE::Cook::PackageArtifactsTests;

	if (!GEditorKismetUtilsProvider)
	{
		AddError(TEXT("GEditorKismetUtilsProvider is unavailable."));
		return false;
	}

	// Unique names, so that a rerun in the same session does not replace the objects of the previous run.
	const FString Suffix = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UBlueprint* ParentBlueprint = CreateTestBlueprint(
		*FString::Printf(TEXT("/Temp/CookPackageArtifactsTest/LevelScriptParentBP_%s"), *Suffix),
		TEXT("LevelScriptParentBP"), ALevelScriptActor::StaticClass());
	if (!ParentBlueprint || !ParentBlueprint->GeneratedClass)
	{
		AddError(TEXT("Could not create a blueprint of ALevelScriptActor."));
		return false;
	}
	const FName ParentPackageName = ParentBlueprint->GetPackage()->GetFName();

	// A map package: a world, its persistent level, and a level script blueprint outered to the level and named after
	// the package, as ULevel::GetLevelScriptBlueprint creates it.
	UPackage* MapPackage = CreatePackage(*FString::Printf(TEXT("/Temp/CookPackageArtifactsTest/Map_%s"), *Suffix));
	MapPackage->SetFlags(RF_Transient);
	const FName MapName(FPackageName::GetShortName(MapPackage->GetFName()));
	UWorld* World = NewObject<UWorld>(MapPackage, MapName);
	World->WorldType = EWorldType::Inactive;
	ULevel* Level = NewObject<ULevel>(World, TEXT("PersistentLevel"));
	World->PersistentLevel = Level;
	Level->OwningWorld = World;
	ULevelScriptBlueprint* LevelScriptBlueprint = Cast<ULevelScriptBlueprint>(
		GEditorKismetUtilsProvider->CreateBlueprint(ParentBlueprint->GeneratedClass, Level, MapName, BPTYPE_LevelScript,
			ULevelScriptBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()));
	if (!LevelScriptBlueprint || !LevelScriptBlueprint->GeneratedClass)
	{
		AddError(TEXT("Could not create a level script blueprint."));
		return false;
	}
	LevelScriptBlueprint->ClearFlags(RF_Standalone);
	Level->LevelScriptBlueprint = LevelScriptBlueprint;

	// The level script blueprint is not a top-level object, but it is found and its compile dependencies are declared.
	TArray<UBlueprint*> Blueprints;
	GetPackageBlueprints(MapPackage, Blueprints);
	TestTrue(TEXT("The level script blueprint is the map's only blueprint"),
		Blueprints.Num() == 1 && Blueprints[0] == LevelScriptBlueprint);
	TArray<FCookDependency> MapDependencies;
	AddBlueprintCompileDependencies(MapPackage, MapDependencies);
	TestTrue(TEXT("The map declares the level script blueprint's parent package"),
		MapDependencies.Contains(FCookDependency::Package(ParentPackageName)));
	TestFalse(TEXT("The map does not declare itself"),
		MapDependencies.Contains(FCookDependency::Package(MapPackage->GetFName())));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
