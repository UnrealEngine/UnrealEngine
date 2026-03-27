// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cooker/ValidationCookArtifact.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Cooker/CookArtifactReader.h"
#include "CookOnTheSide/CookOnTheFlyServer.h"
#include "Engine/Level.h"
#include "JsonUtils/RapidJsonUtils.h"
#include "HAL/PlatformFileManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace UE::Cook
{

namespace Private
{

static const FString ConfigSectionName = TEXT("ValidationSettings");
static const TCHAR JsonKey_WorldValidationCache[] = TEXT("worldValidationCache");
static const TCHAR JsonKey_LastAssetValidationBuildVersion[] = TEXT("lastAssetValidationBuildVersion");

static bool bIncrementalWorldValidationEnabled = false;
static FAutoConsoleVariableRef CVarIncrementalWorldValidationEnabled(
	TEXT("cook.validation.IncrementalWorldValidationEnabled"),
	bIncrementalWorldValidationEnabled,
	TEXT("True if incremental world validation is enabled, where we only validate changed external actors in partitioned worlds"));

static bool bIncrementalValidationRequiresSameBuildVersion = false;
static FAutoConsoleVariableRef CVarIncrementalValidationRequiresSameBuildVersion(
	TEXT("cook.validation.IncrementalValidationRequiresSameBuildVersion"),
	bIncrementalValidationRequiresSameBuildVersion,
	TEXT("True if a different build version needs to re-validate everything, or False if incremental asset validation persists over different build versions"));

} // namespace Private

FValidationCookArtifact::FValidationCookArtifact(UCookOnTheFlyServer& InCOTFS)
	: COTFS(InCOTFS)
	, CurrentBuildVersion(FApp::GetBuildVersion())
	, bIsIncrementalWorldValidationEnabled(Private::bIncrementalWorldValidationEnabled)
{
	// We currently only support incremental world validation for SP ByTheBook cooks (MP cooks would require a IMPCollector)
	if (bIsIncrementalWorldValidationEnabled && (COTFS.GetProcessType() != UE::Cook::EProcessType::SingleProcess || COTFS.GetCookType() != UE::Cook::ECookType::ByTheBook))
	{
		UE_LOGF(LogCook, Warning, "Incremental world validation was requested, but it is only supported by single-process cook-by-the-book cooks. Incremental world validation will be disabled for this cook.");
		bIsIncrementalWorldValidationEnabled = false;
	}
}

FString FValidationCookArtifact::GetArtifactName() const
{
	return TEXT("validation");
}

FConfigFile FValidationCookArtifact::CalculateCurrentSettings(ICookInfo& CookInfo, const ITargetPlatform* TargetPlatform)
{
	// Initialize the artifact data for this platform
	FArtifactData& PlatformArtifactData = PerPlatformData.Add(TargetPlatform);
	PlatformArtifactData.Filename = FPaths::Combine(CookInfo.GetCookMetadataOutputFolder(TargetPlatform), TEXTVIEW("ValidationCookArtifact.json"));

	// Validation doesn't have any settings that affect incremental cooking

	return FConfigFile();
}

void FValidationCookArtifact::CompareSettings(UE::Cook::Artifact::FCompareSettingsContext& Context)
{
	const ITargetPlatform* TargetPlatform = Context.GetTargetPlatform();
	FArtifactData& PlatformArtifactData = PerPlatformData.FindChecked(TargetPlatform);

	// Validation doesn't have any settings that affect incremental cooking
	
	if (LoadCookArtifactFile(Context, PlatformArtifactData))
	{
		UE_LOGF(LogCook, Display, "CookArtifact '%ls' loaded.", *PlatformArtifactData.Filename);
	}

	if (IsAssetValidationEnabledForCook())
	{
		if (Private::bIncrementalValidationRequiresSameBuildVersion && PlatformArtifactData.LastAssetValidationBuildVersion != CurrentBuildVersion)
		{
			UE_LOGF(LogCook, Display, "CookArtifact '%ls' invalidated cook because IncrementalValidationRequiresSameBuildVersion is true and LastAssetValidationBuildVersion != CurrentBuildVersion (old: '%ls', new: '%ls').",
				*PlatformArtifactData.Filename, *PlatformArtifactData.LastAssetValidationBuildVersion, *CurrentBuildVersion);
			Context.RequestFullRecook(true);
			return;
		}

		if (!bIsIncrementalWorldValidationEnabled)
		{
			PlatformArtifactData.WorldValidationCache.Empty();
		}
	}
}

void FValidationCookArtifact::OnInvalidate(const ITargetPlatform* TargetPlatform)
{
	InvalidateCache(TargetPlatform);
}

void FValidationCookArtifact::OnFullRecook(const ITargetPlatform* TargetPlatform)
{
	InvalidateCache(TargetPlatform);
}

void FValidationCookArtifact::UpdateOplogPackages(UE::Cook::Artifact::FUpdateOplogPackagesContext& Context)
{
	const ITargetPlatform* TargetPlatform = Context.GetTargetPlatform();
	FArtifactData& PlatformArtifactData = PerPlatformData.FindChecked(TargetPlatform);

	// Remove any stale data from the persistent artifact
	{
		const TMap<FName, UE::Cook::Artifact::FOplogPackageData>& OplogPackages = Context.GetOplogPackages();
		for (auto It = PlatformArtifactData.WorldValidationCache.CreateIterator(); It; ++It)
		{
			if (!OplogPackages.Contains(It->Key))
			{
				// World is no longer known to the cook; remove it
				It.RemoveCurrent();
				continue;
			}
		}
	}

	// If validation was enabled then we can also update the last build version in the persistent artifact
	if (IsAssetValidationEnabledForCook())
	{
		PlatformArtifactData.LastAssetValidationBuildVersion = CurrentBuildVersion;
	}

	if (SaveCookArtifactFile(PlatformArtifactData))
	{
		UE_LOGF(LogCook, Display, "CookArtifact '%ls' saved.", *PlatformArtifactData.Filename);
	}
	else
	{
		UE_LOGF(LogCook, Warning, "CookArtifact '%ls' failed to save.", *PlatformArtifactData.Filename);
	}
}

void FValidationCookArtifact::FilterExternalActorsToValidate(const FName WorldPackageName, TArray<FAssetData>& InOutExternalActors, const bool bUpdateCache)
{
	if (!bIsIncrementalWorldValidationEnabled || PerPlatformData.IsEmpty())
	{
		return;
	}

	// Read the current hashes for every external actor package
	TMap<FName, FIoHash> NewExternalActorHashes;
	{
		IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
		for (const FAssetData& ExternalActor : InOutExternalActors)
		{
			// Note: TryGetAssetPackageData only takes a read-lock, so this could be parallelized if needed
			FAssetPackageData ExternalActorPackageData;
			if (AssetRegistry.TryGetAssetPackageData(ExternalActor.PackageName, ExternalActorPackageData) == AssetRegistry::EExists::Exists)
			{
				NewExternalActorHashes.Add(ExternalActor.PackageName, ExternalActorPackageData.GetPackageSavedHash());
			}
		}
	}

	// Compare these hashes against any previous state to know what's changed
	// Note: Validation is platform agnostic, so we just use the data for the first platform
	{
		FArtifactData& PlatformArtifactData = PerPlatformData.begin()->Value;
		if (const TMap<FName, FIoHash>* ExternalActorHashes = PlatformArtifactData.WorldValidationCache.Find(WorldPackageName))
		{
			InOutExternalActors.RemoveAll(
				[&NewExternalActorHashes, ExternalActorHashes](const FAssetData& ExternalActor)
				{
					const FIoHash* CurrentHash = NewExternalActorHashes.Find(ExternalActor.PackageName);
					const FIoHash* PreviousHash = ExternalActorHashes->Find(ExternalActor.PackageName);
					return CurrentHash && PreviousHash && *CurrentHash == *PreviousHash && !CurrentHash->IsZero();
				});
		}
	}

	// Persist the current hashes if we were asked to
	if (bUpdateCache)
	{
		for (TTuple<const ITargetPlatform*, FArtifactData>& PerPlatformDataPair : PerPlatformData)
		{
			PerPlatformDataPair.Value.WorldValidationCache.Add(WorldPackageName, NewExternalActorHashes);
		}
	}
}

void FValidationCookArtifact::MarkPackageRequiresFullValidation(const FName PackageName)
{
	for (TTuple<const ITargetPlatform*, FArtifactData>& PerPlatformDataPair : PerPlatformData)
	{
		PerPlatformDataPair.Value.WorldValidationCache.Remove(PackageName);
	}
}

bool FValidationCookArtifact::IsAssetValidationEnabledForCook() const
{
	return EnumHasAnyFlags(COTFS.GetCookValidationOptions(), UE::Cook::ECookValidationOptions::RunAssetValidation);
}

void FValidationCookArtifact::InvalidateCache(const ITargetPlatform* TargetPlatform)
{
	FArtifactData& PlatformArtifactData = PerPlatformData.FindChecked(TargetPlatform);
	FPlatformFileManager::Get().GetPlatformFile().DeleteFile(*PlatformArtifactData.Filename);
	PlatformArtifactData.WorldValidationCache.Reset();
}

bool FValidationCookArtifact::LoadCookArtifactFile(UE::Cook::Artifact::FCompareSettingsContext& Context, FArtifactData& PlatformArtifactData)
{
	TUniquePtr<FArchive> Reader(Context.GetArtifactReader().CreateFileReader(*PlatformArtifactData.Filename));
	if (!Reader)
	{
		return false;
	}

	FString PlatformArtifactJsonString;
	if (!FFileHelper::LoadFileToString(PlatformArtifactJsonString, *Reader.Get()))
	{
		return false;
	}

	TValueOrError<UE::Json::FDocument, UE::Json::FParseError> PlatformArtifactJsonDocument = UE::Json::ParseInPlace(PlatformArtifactJsonString);
	if (PlatformArtifactJsonDocument.HasError())
	{
		return false;
	}

	TOptional<UE::Json::FConstObject> PlatformArtifactJsonRootObject = UE::Json::GetRootObject(PlatformArtifactJsonDocument.GetValue());
	if (!PlatformArtifactJsonRootObject.IsSet())
	{
		return false;
	}

	// Read WorldValidationCache
	if (TOptional<UE::Json::FConstObject> WorldValidationCacheJsonObject = UE::Json::GetObjectField(PlatformArtifactJsonRootObject.GetValue(), Private::JsonKey_WorldValidationCache))
	{
		for (const UE::Json::FMember& WorldValidationCacheJsonEntry : WorldValidationCacheJsonObject.GetValue())
		{
			if (WorldValidationCacheJsonEntry.value.IsObject())
			{
				const FString WorldPackageName = FString(UE::Json::ValueAsStringView(WorldValidationCacheJsonEntry.name));
				const FString ExternalActorsPrefix = ULevel::GetExternalActorsPath(WorldPackageName) / TEXT("");

				TMap<FName, FIoHash>& ExternalActorHashes = PlatformArtifactData.WorldValidationCache.Add(*WorldPackageName);
				for (const UE::Json::FMember& ExternalActorHashesJsonEntry : WorldValidationCacheJsonEntry.value.GetObject())
				{
					if (ExternalActorHashesJsonEntry.value.IsString())
					{
						// Re-add the prefix stripped off during save
						FString ExternalActorPath = FString(UE::Json::ValueAsStringView(ExternalActorHashesJsonEntry.name));
						if (ExternalActorPath.Len() > 0 && ExternalActorPath[0] != TEXT('/'))
						{
							ExternalActorPath.InsertAt(0, ExternalActorsPrefix);
						}

						ExternalActorHashes.Add(*ExternalActorPath, FIoHash(UE::Json::ValueAsStringView(ExternalActorHashesJsonEntry.value)));
					}
				}
			}
		}
	}

	// Read LastAssetValidationBuildVersion
	if (TOptional<FStringView> LastAssetValidationBuildVersionJsonString = UE::Json::GetStringField(PlatformArtifactJsonRootObject.GetValue(), Private::JsonKey_LastAssetValidationBuildVersion))
	{
		PlatformArtifactData.LastAssetValidationBuildVersion = LastAssetValidationBuildVersionJsonString.GetValue();
	}

	return true;
}

bool FValidationCookArtifact::SaveCookArtifactFile(FArtifactData& PlatformArtifactData)
{
	UE::Json::FDocument PlatformArtifactJsonDocument(rapidjson::kObjectType);
	{
		UE::Json::FObject PlatformArtifactJsonRootObject = PlatformArtifactJsonDocument.GetObject();
		UE::Json::FAllocator& PlatformArtifactJsonAllocator = PlatformArtifactJsonDocument.GetAllocator();

		// Add WorldValidationCache
		{
			UE::Json::FValue WorldValidationCacheJsonObject(rapidjson::kObjectType);
			PlatformArtifactData.WorldValidationCache.KeySort(FNameLexicalLess());
			for (TTuple<FName, TMap<FName, FIoHash>>& WorldValidationCachePair : PlatformArtifactData.WorldValidationCache)
			{
				const FString ExternalActorsPrefix = ULevel::GetExternalActorsPath(WorldValidationCachePair.Key.ToString()) / TEXT("");

				UE::Json::FValue ExternalActorHashesJsonObject(rapidjson::kObjectType);
				WorldValidationCachePair.Value.KeySort(FNameLexicalLess());
				for (const TTuple<FName, FIoHash>& ExternalActorHashesPair : WorldValidationCachePair.Value)
				{
					// All external actors in this world have a common prefix, so strip that off when saving for compactness
					FString ExternalActorPath = ExternalActorHashesPair.Key.ToString();
					ExternalActorPath.RemoveFromStart(ExternalActorsPrefix);

					ExternalActorHashesJsonObject.AddMember(
						UE::Json::MakeStringValue(ExternalActorPath, PlatformArtifactJsonAllocator),
						UE::Json::MakeStringValue(LexToString(ExternalActorHashesPair.Value), PlatformArtifactJsonAllocator),
						PlatformArtifactJsonAllocator);
				}
				WorldValidationCacheJsonObject.AddMember(
					UE::Json::MakeStringValue(FNameBuilder(WorldValidationCachePair.Key).ToView(), PlatformArtifactJsonAllocator),
					MoveTemp(ExternalActorHashesJsonObject),
					PlatformArtifactJsonAllocator);
			}
			PlatformArtifactJsonRootObject.AddMember(
				UE::Json::MakeStringRef(Private::JsonKey_WorldValidationCache),
				MoveTemp(WorldValidationCacheJsonObject),
				PlatformArtifactJsonAllocator);
		}

		// Add LastAssetValidationBuildVersion
		PlatformArtifactJsonRootObject.AddMember(
			UE::Json::MakeStringRef(Private::JsonKey_LastAssetValidationBuildVersion), 
			UE::Json::MakeStringValue(PlatformArtifactData.LastAssetValidationBuildVersion, PlatformArtifactJsonAllocator), 
			PlatformArtifactJsonAllocator);
	}

	const FString PlatformArtifactJsonString = UE::Json::WritePretty(PlatformArtifactJsonDocument);
	if (!FFileHelper::SaveStringToFile(PlatformArtifactJsonString, *PlatformArtifactData.Filename, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		return false;
	}

	return true;
}

} // namespace UE::Cook
