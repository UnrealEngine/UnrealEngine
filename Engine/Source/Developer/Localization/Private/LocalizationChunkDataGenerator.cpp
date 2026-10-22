// Copyright Epic Games, Inc. All Rights Reserved.

#include "LocalizationChunkDataGenerator.h"

#include "Interfaces/IPluginManager.h"
#include "Internationalization/Text.h"
#include "LocTextHelper.h"
#include "Logging/LogCategory.h"
#include "Logging/LogMacros.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Templates/UnrealTemplate.h"
#include "TextLocalizationResourceGenerator.h"
#include "Trace/Detail/Channel.h"
#include "UObject/NameTypes.h"
#include "Async/ParallelFor.h"

class FArchiveEntry;

DEFINE_LOG_CATEGORY_STATIC(LogLocalizationChunkDataGenerator, Log, All);

namespace LocalizationChunkDataGeneratorPrivate
{

/** Get the chunks that the GameFeatureData of the given plugin was cooked into, which is empty if there is no such asset in any chunk or if the only chunk was the catch-all chunk. Like any other package, it may be in more than one chunk. */
TArray<int32> FindGameFeatureDataChunkIds(const IPlugin& InPlugin, const TMap<int32, TSet<FName>>& InAllChunks, const int32 InCatchAllChunkId)
{
	// The GameFeatureData asset is at the root of the plugin, and is named either "GameFeatureData" or after the plugin
	const FName CandidatePackageNames[] = {
		FName(*FString::Printf(TEXT("/%s/GameFeatureData"), *InPlugin.GetName()), FNAME_Find),
		FName(*FString::Printf(TEXT("/%s/%s"), *InPlugin.GetName(), *InPlugin.GetName()), FNAME_Find),
	};

	TArray<int32> PluginChunkIds;
	for (const TPair<int32, TSet<FName>>& ChunkPair : InAllChunks)
	{
		for (const FName CandidatePackageName : CandidatePackageNames)
		{
			if (!CandidatePackageName.IsNone() && ChunkPair.Value.Contains(CandidatePackageName))
			{
				PluginChunkIds.Add(ChunkPair.Key);
				break;
			}
		}
	}

	// Sorted for deterministic output, as InAllChunks is iterated in arbitrary order
	PluginChunkIds.Sort();
	
	// If we only have one chunk and that chunk is the catch-all chunk, just return an empty array as the catch-all is the default chunk
	if (PluginChunkIds.Num() == 1 && PluginChunkIds[0] == InCatchAllChunkId)
	{
		PluginChunkIds.Reset();
	}

	return PluginChunkIds;
}

}

bool FLocalizationChunkDataGenerator::FPluginChunkPathTree::AddDirectory(FStringView InRelativeDirectory, TArray<int32> InChunkIds)
{
	int32 NodeIndex = 0;
	while (!InRelativeDirectory.IsEmpty())
	{
		FStringView Segment = InRelativeDirectory;
		int32 SlashIndex = INDEX_NONE;
		if (InRelativeDirectory.FindChar(TEXT('/'), SlashIndex))
		{
			Segment = InRelativeDirectory.Left(SlashIndex);
			InRelativeDirectory.RightChopInline(SlashIndex + 1);
		}
		else
		{
			InRelativeDirectory = FStringView();
		}

		if (Segment.IsEmpty())
		{
			return false;
		}

		if (const int32* ExistingChildIndex = Nodes[NodeIndex].Children.FindByHash(GetTypeHash(Segment), Segment))
		{
			NodeIndex = *ExistingChildIndex;
		}
		else
		{
			const int32 NewChildIndex = Nodes.AddDefaulted();
			Nodes[NodeIndex].Children.Add(FString(Segment), NewChildIndex);
			NodeIndex = NewChildIndex;
		}
	}

	if (NodeIndex == 0)
	{
		return false;
	}

	Nodes[NodeIndex].ChunkIds = MoveTemp(InChunkIds);
	return true;
}

TConstArrayView<int32> FLocalizationChunkDataGenerator::FPluginChunkPathTree::FindChunkIds(FStringView InRelativePath) const
{
	TConstArrayView<int32> BestChunkIds;
	int32 NodeIndex = 0;

	// Only the directory segments are walked, as the last segment is the file name
	int32 SlashIndex = INDEX_NONE;
	while (InRelativePath.FindChar(TEXT('/'), SlashIndex))
	{
		const FStringView Segment = InRelativePath.Left(SlashIndex);
		InRelativePath.RightChopInline(SlashIndex + 1);

		if (Segment.IsEmpty())
		{
			return TConstArrayView<int32>();
		}

		const int32* ChildIndex = Nodes[NodeIndex].Children.FindByHash(GetTypeHash(Segment), Segment);
		if (!ChildIndex)
		{
			break;
		}

		NodeIndex = *ChildIndex;
		if (!Nodes[NodeIndex].ChunkIds.IsEmpty())
		{
			BestChunkIds = Nodes[NodeIndex].ChunkIds;
		}
	}

	return BestChunkIds;
}

FLocalizationChunkDataGenerator::FLocalizationChunkDataGenerator(const int32 InCatchAllChunkId, TArray<FChunkedLocalizationTarget> InLocalizationTargetsToChunk, TArray<FString> InAllCulturesToCook, const TMap<int32, TSet<FName>>& InAllChunks)
	: CatchAllChunkId(InCatchAllChunkId)
	, LocalizationTargetsToChunk(MoveTemp(InLocalizationTargetsToChunk))
	, AllCulturesToCook(MoveTemp(InAllCulturesToCook))
{
	AllPotentialContentRoots.Add(TEXT("/Engine/"));
	AllPotentialContentRoots.Add(TEXT("/Game/"));

	const FString ProjectDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());

	// Cache information about potential plugin content roots, including plugins that aren't currently loaded that we may have gathered localization data from
	{
		TArray<TSharedRef<IPlugin>> AllPlugins = IPluginManager::Get().GetDiscoveredPlugins();
		for (TSharedRef<IPlugin> Plugin : AllPlugins)
		{
			bool bShouldRemap = false;
			if (Plugin->CanContainContent())
			{
				AllPotentialContentRoots.Add(FString::Printf(TEXT("/%s/"), *Plugin->GetName()));

				// Some plugins may re-map their content onto /Game during cook, so we need to take this into account when chunking the localization data
				const FString PluginConfigFilename = Plugin->GetBaseDir() / TEXT("Config") / FString::Printf(TEXT("Default%s.ini"), *Plugin->GetName());

				// Note: We don't use GConfig directly here, as not all of these plugins may currently be loaded
				// This means we need to load their config file directly to access this setting...
				FConfigFile PluginConfig;
				PluginConfig.Read(PluginConfigFilename);

				PluginConfig.GetBool(TEXT("PluginSettings"), TEXT("RemapPluginContentToGame"), bShouldRemap);
			}
			
			if (bShouldRemap)
			{
				PluginContentRootsMappedToGameRoot.Add(FString::Printf(TEXT("/%s/"), *Plugin->GetName()));
			}
			else
			{
				// A remapped plugin is skipped as its GameFeatureData package name is relative to /Game, so it can't be told apart from other plugins
				if (TArray<int32> PluginChunkIds = LocalizationChunkDataGeneratorPrivate::FindGameFeatureDataChunkIds(*Plugin, InAllChunks, CatchAllChunkId);
					!PluginChunkIds.IsEmpty())
				{
					FString PluginRelativeDir = FPaths::ConvertRelativePathToFull(Plugin->GetBaseDir());
					if (FPaths::MakePathRelativeTo(PluginRelativeDir, *ProjectDir))
					{
						const FString PluginChunkIdsString = FString::JoinBy(PluginChunkIds, TEXT(", "), [](const int32 ChunkId) { return FString::FromInt(ChunkId); });
						if (PluginChunkPathTree.AddDirectory(PluginRelativeDir, MoveTemp(PluginChunkIds)))
						{
							UE_LOGF(LogLocalizationChunkDataGenerator, Verbose, "Plugin '%ls' (path: %ls) is associated with chunk(s) %ls for its non-package localization text.", *Plugin->GetName(), *PluginRelativeDir, *PluginChunkIdsString);
						}
						else
						{
							UE_LOGF(LogLocalizationChunkDataGenerator, Warning, "Plugin '%ls' (path: %ls) did not have a valid path, so its non-package localization text will be put in the catch-all chunk.", *Plugin->GetName(), *PluginRelativeDir);
						}
					}
				}
			}
		}
	}
}

void FLocalizationChunkDataGenerator::GenerateChunkData(const int32 InChunkId, const TSet<FName>& InPackagesInChunk, TArray<FString>& OutChunkFilenames)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FLocalizationChunkDataGenerator::GenerateChunkData);

	// The primary chunk doesn't gain a suffix to make it unique, as it is replacing the offline localization data that is usually staged verbatim
	const bool bIsPrimaryChunk = InChunkId == 0;

	// The catch-all chunk is the only chunk that can contain non-asset localization data (this is chunk 0 by default)
	const bool bIsCatchAllChunk = InChunkId == CatchAllChunkId;

	// We can skip empty non-primary and non-catch-all chunks
	if (!bIsPrimaryChunk && !bIsCatchAllChunk && InPackagesInChunk.Num() == 0)
	{
		return;
	}

	ConditionalCacheLocalizationTargetData();

	// We can skip this if we're not actually chunking any localization data
	if (CachedLocalizationTargetData.Num() == 0)
	{
		return;
	}

	for (FCachedLocalizationTargetData& CachedLocalizationTargetDataEntry : CachedLocalizationTargetData)
	{
		const TSharedPtr<FLocTextHelper>& SourceLocTextHelper = CachedLocalizationTargetDataEntry.LocTextHelper;

		// If this target has no helper, then it was either an invalid target or failed to load when caching - skip it here
		if (!SourceLocTextHelper)
		{
			continue;
		}

		// Prepare to produce the localization target for this chunk.
		const FChunkedLocalizationTarget& Target = CachedLocalizationTargetDataEntry.LocalizationTarget;
		const TArray<FString> AvailableCulturesToCook = SourceLocTextHelper->GetAllCultures();
		const FString ChunkTargetName = TextLocalizationResourceUtil::GetLocalizationTargetNameForChunkId(SourceLocTextHelper->GetTargetName(), InChunkId);
		// Destination roots come from the target's descriptor so plugin-owned targets could be written beside their plugin.
		const FString ChunkTargetContentRoot = Target.ContentDestRoot / ChunkTargetName;
		const FString ChunkTargetMetadataRoot = Target.MetadataDestRoot / ChunkTargetName;

		// Produce a filtered set of data that can be used to produce the LocRes for each chunk
		bool bChunkHasText = false;
		FLocTextHelper ChunkLocTextHelper(ChunkTargetMetadataRoot, FString::Printf(TEXT("%s.manifest"), *ChunkTargetName), FString::Printf(TEXT("%s.archive"), *ChunkTargetName), SourceLocTextHelper->GetNativeCulture(), SourceLocTextHelper->GetForeignCultures(), nullptr);
		ChunkLocTextHelper.LoadAll(ELocTextHelperLoadFlags::Create); // Create the in-memory manifest and archives
		FCriticalSection EnumerateGuard;
		SourceLocTextHelper->EnumerateSourceTextsParallel([this, InChunkId, bIsPrimaryChunk, bIsCatchAllChunk, SourceLocTextHelper, &bChunkHasText, &ChunkLocTextHelper, &InPackagesInChunk, &AvailableCulturesToCook, &EnumerateGuard](TSharedRef<FManifestEntry> InManifestEntry)
		{
			for (const FManifestContext& ManifestContext : InManifestEntry->Contexts)
			{
				bool bIncludeInChunk = bIsCatchAllChunk;
				bool bIsAssetText = false;
				{
					// Note: We can't use FPackageName::IsValidLongPackageName in the tests below, as not all plugins we gathered localization from may be loaded during cook meaning the unmapped path wouldn't be recognized as a valid package root
					FString SourcePackageName = FPackageName::ObjectPathToPackageName(ManifestContext.SourceLocation);

					// Some plugins may re-map their content onto /Game during cook, so we need to take this into account when chunking the localization data
					for (const FString& PluginContentRootMappedToGameRoot : PluginContentRootsMappedToGameRoot)
					{
						if (SourcePackageName.RemoveFromStart(PluginContentRootMappedToGameRoot))
						{
							SourcePackageName.InsertAt(0, TEXT("/Game/"));
							break;
						}
					}

					// Is this from a potential content root? If so, treat it as an asset and test whether it was cooked into this chunk
					for (const FString& PotentialContentRoot : AllPotentialContentRoots)
					{
						if (SourcePackageName.StartsWith(PotentialContentRoot))
						{
							bIncludeInChunk = InPackagesInChunk.Contains(*SourcePackageName);
							bIsAssetText = true;
							break;
						}
					}
				}

				// Non-asset text belongs to the chunk of the plugin containing its source file, falling back to the catch-all chunk
				if (!bIsAssetText)
				{
					const TConstArrayView<int32> PluginChunkIds = PluginChunkPathTree.FindChunkIds(ManifestContext.SourceLocation);
					bIncludeInChunk = PluginChunkIds.IsEmpty() ? bIsCatchAllChunk : PluginChunkIds.Contains(InChunkId);
				}

				if (bIncludeInChunk)
				{
					if (bIsPrimaryChunk)
					{
						UE_LOGF(LogLocalizationChunkDataGenerator, Verbose, "Left '%ls,%ls' (location: %ls) in chunk %d (primary).", *InManifestEntry->Namespace.GetString(), *ManifestContext.Key.GetString(), *ManifestContext.SourceLocation, InChunkId);
					}
					else if (bIsCatchAllChunk)
					{
						UE_LOGF(LogLocalizationChunkDataGenerator, Verbose, "Moved '%ls,%ls' (location: %ls) to chunk %d (catch-all).", *InManifestEntry->Namespace.GetString(), *ManifestContext.Key.GetString(), *ManifestContext.SourceLocation, InChunkId);
					}
					else
					{
						UE_LOGF(LogLocalizationChunkDataGenerator, Verbose, "Moved '%ls,%ls' (location: %ls) to chunk %d.", *InManifestEntry->Namespace.GetString(), *ManifestContext.Key.GetString(), *ManifestContext.SourceLocation, InChunkId);
					}
				}

				if (bIncludeInChunk)
				{
					FScopeLock _(&EnumerateGuard);

					bChunkHasText = true;
					ChunkLocTextHelper.AddSourceText(InManifestEntry->Namespace, InManifestEntry->Source, ManifestContext);
					for (const FString& CultureToCook : AvailableCulturesToCook)
					{
						TSharedPtr<FArchiveEntry> SourceTranslationEntry = SourceLocTextHelper->FindTranslation(CultureToCook, InManifestEntry->Namespace, ManifestContext.Key, ManifestContext.KeyMetadataObj);
						if (SourceTranslationEntry)
						{
							ChunkLocTextHelper.AddTranslation(CultureToCook, SourceTranslationEntry.ToSharedRef());
						}
					}
				}
			}

			return true; // continue enumeration
		}, false);

		// We can skip empty non-primary chunks entirely: chunks that hold data for a target are declared in the target's primary LocMeta
		if (!bIsPrimaryChunk && !bChunkHasText)
		{
			continue;
		}

		// Save the manifest and archives for debug purposes within the metadata folder
		// This won't add them to the build, and we don't care if this fails as it's only for debugging
		ChunkLocTextHelper.SaveAll();

		// Sort the manifest to ensure the LocRes output is deterministic, as this was populated via a ParallelFor
		ChunkLocTextHelper.SortManifest();

		// Produce the LocMeta file for the chunked target
		{
			FString ChunkLocMetaFilename = ChunkTargetContentRoot / FString::Printf(TEXT("%s.locmeta"), *ChunkTargetName);

			FTextLocalizationMetaDataResource ChunkLocMeta;
			if (!FTextLocalizationResourceGenerator::GenerateLocMeta(ChunkLocTextHelper, FString::Printf(TEXT("%s.locres"), *ChunkTargetName), ChunkLocMeta))
			{
				UE_LOGF(LogLocalizationChunkDataGenerator, Error, "Failed to generate meta-data for localization target '%ls' when chunking localization data.", *ChunkTargetName);
			}
			else
			{
				ChunkLocMeta.CompiledCultures.RemoveAll([this](const FString& CompiledCulture)
				{
					return !AllCulturesToCook.Contains(CompiledCulture);
				});

				if (bIsPrimaryChunk)
				{
					// Primary LocMeta declares every chunk this target is split across, which is known only when all chunks are generated, so cache it for FinalizeGeneratedChunks to write
					CachedLocalizationTargetDataEntry.PrimaryLocMetaPath = ChunkLocMetaFilename;
					CachedLocalizationTargetDataEntry.PrimaryLocMeta = MoveTemp(ChunkLocMeta);
					OutChunkFilenames.Add(MoveTemp(ChunkLocMetaFilename));
				}
				else
				{
					CachedLocalizationTargetDataEntry.RelativeChunks.AddUnique(InChunkId);

					if (ChunkLocMeta.SaveToFile(ChunkLocMetaFilename))
					{
						OutChunkFilenames.Add(MoveTemp(ChunkLocMetaFilename));
					}
					else
					{
						UE_LOGF(LogLocalizationChunkDataGenerator, Error, "Failed to write meta-data for localization target '%ls' when chunking localization data.", *ChunkTargetName);
					}
				}
			}
		}

		// Produce the LocRes files for each culture of the chunk target
		for (const FString& CultureToCook : AvailableCulturesToCook)
		{
			// This is an extra sanity check as the native culture of the target may not be being cooked
			if (!AllCulturesToCook.Contains(CultureToCook))
			{
				continue;
			}

			FString ChunkLocResFilename = ChunkTargetContentRoot / CultureToCook / FString::Printf(TEXT("%s.locres"), *ChunkTargetName);

			FTextLocalizationResource ChunkLocRes;
			TMap<FName, TSharedRef<FTextLocalizationResource>> UnusedPerPlatformLocRes;
			if (FTextLocalizationResourceGenerator::GenerateLocRes(ChunkLocTextHelper, CultureToCook, CachedLocalizationTargetDataEntry.GenerateLocResFlags, ChunkLocResFilename, ChunkLocRes, UnusedPerPlatformLocRes) && ChunkLocRes.SaveToFile(ChunkLocResFilename))
			{
				OutChunkFilenames.Add(MoveTemp(ChunkLocResFilename));
			}
			else
			{
				UE_LOGF(LogLocalizationChunkDataGenerator, Error, "Failed to generate resource data for localization target '%ls' when chunking localization data.", *ChunkTargetName);
			}
		}
	}
}

bool FLocalizationChunkDataGenerator::FinalizeGeneratedChunks()
{
	bool bAllTargetsSucceed = true;

	for (FCachedLocalizationTargetData& CachedLocalizationTargetDataEntry : CachedLocalizationTargetData)
	{
		const FString& LocalizationTarget = CachedLocalizationTargetDataEntry.LocalizationTarget.TargetName;

		if (CachedLocalizationTargetDataEntry.PrimaryLocMetaPath.IsEmpty())
		{
			if (!CachedLocalizationTargetDataEntry.RelativeChunks.IsEmpty())
			{
				// Chunked locres exists for a target whose primary LocMeta was never produced, so there is no way those chunks could be loaded by FTextLocalizationManager
				UE_LOGF(LogLocalizationChunkDataGenerator, Error, "Localization target '%ls' was split across %d chunk(s) but produced no primary locmeta.", *LocalizationTarget, CachedLocalizationTargetDataEntry.RelativeChunks.Num());
				bAllTargetsSucceed = false;
			}
			continue;
		}

		// Sorted for deterministic output, as chunk IDs arrive in the caller's iteration order
		CachedLocalizationTargetDataEntry.RelativeChunks.Sort();
		CachedLocalizationTargetDataEntry.PrimaryLocMeta.RelativeChunks = CachedLocalizationTargetDataEntry.RelativeChunks;

		if (CachedLocalizationTargetDataEntry.PrimaryLocMeta.SaveToFile(CachedLocalizationTargetDataEntry.PrimaryLocMetaPath))
		{
			UE_LOGF(LogLocalizationChunkDataGenerator, Display, "Localization target '%ls' is split across %d chunk(s).", *LocalizationTarget, CachedLocalizationTargetDataEntry.RelativeChunks.Num());
		}
		else
		{
			UE_LOGF(LogLocalizationChunkDataGenerator, Error, "Failed to write meta-data for localization target '%ls' when chunking localization data.", *LocalizationTarget);
			bAllTargetsSucceed = false;
		}

		// Clear so a second call neither rewrites the file nor reports the missing-primary error above
		CachedLocalizationTargetDataEntry.PrimaryLocMetaPath.Reset();
		CachedLocalizationTargetDataEntry.RelativeChunks.Reset();
	}

	return bAllTargetsSucceed;
}

void FLocalizationChunkDataGenerator::ConditionalCacheLocalizationTargetData()
{
	// We can skip this if we're not actually chunking or staging any localization data
	if (LocalizationTargetsToChunk.Num() == 0 || AllCulturesToCook.Num() == 0)
	{
		return;
	}

	// Already cached?
	if (LocalizationTargetsToChunk.Num() == CachedLocalizationTargetData.Num())
	{
		return;
	}

	auto DoesTargetAllowStaleTranslations =
		[](const FString& LocalizationTarget) -> bool
		{
			// Note: We have to try and load this from the gather config data, as this information is not mirrored in the LocMeta file
			const FString PotentialConfigPaths[] = {
				FPaths::Combine(FPaths::ProjectConfigDir(), TEXTVIEW("Localization"), LocalizationTarget + TEXTVIEW("_Compile.ini")),
				FPaths::Combine(FPaths::ProjectConfigDir(), TEXTVIEW("Localization"), LocalizationTarget + TEXTVIEW(".ini")),
			};

			for (const FString& PotentialConfigPath : PotentialConfigPaths)
			{
				if (!FPaths::FileExists(PotentialConfigPath))
				{
					continue;
				}

				const FConfigFile* LocalizationConfig = GConfig->Find(PotentialConfigPath); // Note: Find also loads if needed
				if (!LocalizationConfig)
				{
					continue;
				}

				UE_LOGF(LogLocalizationChunkDataGenerator, Log, "Loaded config for localization target '%ls' (from: '%ls')", *LocalizationTarget, *PotentialConfigPath);

				// Look for bSkipSourceCheck in any section of this config file
				bool bSkipSourceCheck = false;
				for (const TTuple<FString, FConfigSection>& SectionPair : *LocalizationConfig)
				{
					if (SectionPair.Value.GetBool(TEXT("bSkipSourceCheck"), bSkipSourceCheck))
					{
						break;
					}
				}

				// Clean-up the config we loaded above
				GConfig->UnloadFile(PotentialConfigPath);

				return bSkipSourceCheck;
			}

			UE_LOGF(LogLocalizationChunkDataGenerator, Log, "Could not find any config for localization target '%ls'", *LocalizationTarget);

			return false;
		};

	CachedLocalizationTargetData.Reset(LocalizationTargetsToChunk.Num());
	for (const FChunkedLocalizationTarget& Target : LocalizationTargetsToChunk)
	{
		const FString& LocalizationTarget = Target.TargetName;

		FCachedLocalizationTargetData& CachedLocalizationTargetDataEntry = CachedLocalizationTargetData.AddDefaulted_GetRef();
		CachedLocalizationTargetDataEntry.LocalizationTarget = Target;
		CachedLocalizationTargetDataEntry.GenerateLocResFlags = DoesTargetAllowStaleTranslations(LocalizationTarget) ? EGenerateLocResFlags::AllowStaleTranslations : EGenerateLocResFlags::None;

		// Check if this target exist. The source root is supplied by the caller, so the target doesn't need to be located under the project (e.g., a plugin-owned target reads from its own 'Content/Localization').
		const FString& SourceRootPath = Target.SourceRoot;
		if (!FPaths::DirectoryExists(SourceRootPath))
		{
			UE_LOGF(LogLocalizationChunkDataGenerator, Warning, "Failed to find localization target for '%ls' when chunking localization data. Is its source root correct? - %ls", *LocalizationTarget, *SourceRootPath);
			continue;
		}

		// Work out what the native culture is
		FString SourceNativeCulture;
		{
			const FString SourceLocMetaFilename = SourceRootPath / FString::Printf(TEXT("%s.locmeta"), *LocalizationTarget);

			FTextLocalizationMetaDataResource SourceLocMeta;
			if (!SourceLocMeta.LoadFromFile(SourceLocMetaFilename))
			{
				UE_LOGF(LogLocalizationChunkDataGenerator, Error, "Failed to load meta-data for localization target '%ls' when chunking localization data. Re-compile the localization target to generate the LocMeta file.", *LocalizationTarget);
				continue;
			}

			SourceNativeCulture = SourceLocMeta.NativeCulture;
		}

		// Work out which of the desired cultures this target actually supports
		TArray<FString> SourceForeignCulturesToCook;
		for (const FString& CultureToCook : AllCulturesToCook)
		{
			if (CultureToCook == SourceNativeCulture)
			{
				continue;
			}

			const FString LocalizationTargetCulturePath = SourceRootPath / CultureToCook;
			if (FPaths::DirectoryExists(LocalizationTargetCulturePath))
			{
				SourceForeignCulturesToCook.Add(CultureToCook);
			}
		}

		// Load the data for this target
		CachedLocalizationTargetDataEntry.LocTextHelper = MakeShared<FLocTextHelper>(SourceRootPath, FString::Printf(TEXT("%s.manifest"), *LocalizationTarget), FString::Printf(TEXT("%s.archive"), *LocalizationTarget), SourceNativeCulture, SourceForeignCulturesToCook, nullptr);
		{
			FText LoadError;
			if (CachedLocalizationTargetDataEntry.LocTextHelper->LoadAll(ELocTextHelperLoadFlags::Load, &LoadError))
			{
				UE_LOGF(LogLocalizationChunkDataGenerator, Log, "Loaded data for localization target '%ls'", *LocalizationTarget);
			}
			else
			{
				CachedLocalizationTargetDataEntry.LocTextHelper.Reset();
				UE_LOGF(LogLocalizationChunkDataGenerator, Error, "Failed to load data for localization target '%ls' when chunking localization data: %ls", *LocalizationTarget, *LoadError.ToString());
				continue;
			}
		}
	}
}
