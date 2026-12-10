// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LocalizationChunkDataGenerator.h"

#include "Algo/AllOf.h"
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

namespace UE::LocalizationChunking
{

namespace Private
{

/** True when the primary output of the target holds this text: the text of chunk 0, and the text that is in all primary chunks */
bool IsInPrimaryOutput(const FChunkedLocalizationTarget& InTarget, const TConstArrayView<int32> InContextChunks)
{
	return InContextChunks.Contains(0)
		|| (!InTarget.PrimaryChunks.IsEmpty() && Algo::AllOf(InTarget.PrimaryChunks, [InContextChunks](const int32 PrimaryChunkId) { return InContextChunks.Contains(PrimaryChunkId); }));
}

} // namespace Private

TArray<int32> FindGameFeatureDataChunks(const IPlugin& InPlugin, const TMap<int32, TSet<FName>>& InFilesPerChunk, const int32 InCatchAllChunkId)
{
	// The GameFeatureData asset is at the root of the plugin, and is named either "GameFeatureData" or after the plugin
	const FName CandidatePackageNames[] = {
		FName(*FString::Printf(TEXT("/%s/GameFeatureData"), *InPlugin.GetName()), FNAME_Find),
		FName(*FString::Printf(TEXT("/%s/%s"), *InPlugin.GetName(), *InPlugin.GetName()), FNAME_Find),
	};

	TArray<int32> PluginChunkIds;
	for (const TPair<int32, TSet<FName>>& ChunkPair : InFilesPerChunk)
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

	// Sorted for deterministic output, as InFilesPerChunk is iterated in arbitrary order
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

FLocalizationChunkDataGenerator::FLocalizationChunkDataGenerator(const int32 InCatchAllChunkId, TArray<FChunkedLocalizationTarget> InLocalizationTargetsToChunk, TArray<FString> InAllCulturesToCook, const TMap<int32, TSet<FName>>& InFilesPerChunk)
	: CatchAllChunkId(InCatchAllChunkId)
	, LocalizationTargetsToChunk(MoveTemp(InLocalizationTargetsToChunk))
	, AllCulturesToCook(MoveTemp(InAllCulturesToCook))
{
	// One lookup per manifest context, instead of testing every context against every chunk.
	for (const TPair<int32, TSet<FName>>& Chunk : InFilesPerChunk)
	{
		for (const FName PackageName : Chunk.Value)
		{
			FileToChunks.FindOrAdd(PackageName).Add(Chunk.Key);
		}
	}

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
				if (TArray<int32> PluginChunkIds = UE::LocalizationChunking::FindGameFeatureDataChunks(*Plugin, InFilesPerChunk, CatchAllChunkId);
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

TConstArrayView<int32> FLocalizationChunkDataGenerator::GetContextChunks(const FManifestContext& InContext) const
{
	// Note: We can't use FPackageName::IsValidLongPackageName in the tests below, as not all plugins we gathered localization from may be loaded during cook meaning the unmapped path wouldn't be recognized as a valid package root
	FString SourcePackageName = FPackageName::ObjectPathToPackageName(InContext.SourceLocation);

	// Some plugins may re-map their content onto /Game during cook, so we need to take this into account when chunking the localization data
	for (const FString& PluginContentRootMappedToGameRoot : PluginContentRootsMappedToGameRoot)
	{
		if (SourcePackageName.RemoveFromStart(PluginContentRootMappedToGameRoot))
		{
			SourcePackageName.InsertAt(0, TEXT("/Game/"));
			break;
		}
	}

	// A package that the chunk assignment holds is an asset, also when this run does not know its content root. Its text
	// thus follows its package. A name that is not in the name table is not in FileToChunks either, so do not add it.
	if (const TArray<int32, TInlineAllocator<2>>* Chunks = FileToChunks.Find(FName(*SourcePackageName, FNAME_Find)))
	{
		return *Chunks;
	}

	// An asset under a known content root that no chunk holds gets no chunk
	for (const FString& PotentialContentRoot : AllPotentialContentRoots)
	{
		if (SourcePackageName.StartsWith(PotentialContentRoot))
		{
			return TConstArrayView<int32>();
		}
	}

	TConstArrayView<int32> PluginChunks = PluginChunkPathTree.FindChunkIds(InContext.SourceLocation);
	return PluginChunks.IsEmpty() ? MakeArrayView(&CatchAllChunkId, 1) : PluginChunks;
}

void FLocalizationChunkDataGenerator::SetAssignedFileFilter(TFunction<bool(const FString&)> InIsFileAssigned)
{
	IsFileAssigned = MoveTemp(InIsFileAssigned);
}

void FLocalizationChunkDataGenerator::FilterSplitTargets()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FLocalizationChunkDataGenerator::FilterSplitTargets);

	ConditionalCacheLocalizationTargetData();

	int32 NumSplit = 0;
	int32 NumSkipped = 0;
	int32 NumNotLoaded = 0;
	for (FCachedLocalizationTargetData& Entry : CachedLocalizationTargetData)
	{
		if (Entry.bSkipChunking)
		{
			// An earlier call flagged this target already
			++NumSkipped;
			continue;
		}

		if (!Entry.LocTextHelper)
		{
			// Its source data would ship unsplit, with the text of the other chunks, so fail the run
			++NumNotLoaded;
			bHasErrors = true;
			continue;
		}

		const int32 PrimaryOutputChunkId = Entry.LocalizationTarget.GetPrimaryOutputChunkId();
		if (PrimaryOutputChunkId == INDEX_NONE)
		{
			++NumSplit;
			continue;
		}

		TSet<int32> OccupiedChunks;
		bool bHasTextWithNoChunk = false;
		const FChunkedLocalizationTarget& Target = Entry.LocalizationTarget;
		Entry.LocTextHelper->EnumerateSourceTexts([this, &Target, &OccupiedChunks, &bHasTextWithNoChunk](TSharedRef<FManifestEntry> InManifestEntry)
		{
			for (const FManifestContext& ManifestContext : InManifestEntry->Contexts)
			{
				const TConstArrayView<int32> ContextChunks = GetContextChunks(ManifestContext);
				// Asset text whose package no chunk holds. The build does not ship that asset, so it must not ship its text.
				bHasTextWithNoChunk |= ContextChunks.IsEmpty();

				// The primary output ships in each primary chunk, so text that it holds needs no output of a primary chunk
				const bool bInPrimaryOutput = UE::LocalizationChunking::Private::IsInPrimaryOutput(Target, ContextChunks);
				for (const int32 ContextChunkId : ContextChunks)
				{
					if (!bInPrimaryOutput || !Target.PrimaryChunks.Contains(ContextChunkId))
					{
						OccupiedChunks.Add(ContextChunkId);
					}
				}
			}
			return true; // continue enumeration
		}, false);

		// The primary output holds the text of chunk 0 and of the chunk that writes it, so only text in other chunks
		// needs a split. The primary output also leaves out the text that no chunk holds. Without such text, the
		// source data of the target is already its full primary output.
		OccupiedChunks.Remove(0);
		OccupiedChunks.Remove(PrimaryOutputChunkId);
		if (!OccupiedChunks.IsEmpty() || bHasTextWithNoChunk)
		{
			++NumSplit;
			continue;
		}

		Entry.bSkipChunking = true;
		Entry.LocTextHelper.Reset();
		++NumSkipped;
	}

	UE_LOGF(LogLocalizationChunkDataGenerator, Display, "Chunking %d localization target(s). %d need no split. %d failed to load.",
		NumSplit, NumSkipped, NumNotLoaded);
}

void FLocalizationChunkDataGenerator::GenerateChunkData(const int32 InChunkId, const TSet<FName>& InPackagesInChunk, TArray<FString>& OutChunkFilenames)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FLocalizationChunkDataGenerator::GenerateChunkData);

	// The catch-all chunk gets the text that has no other chunk, for example non-asset text that no plugin owns (this is chunk 0 by default)
	const bool bIsCatchAllChunk = InChunkId == CatchAllChunkId;

	// We can skip empty chunks, except chunk 0 and the catch-all chunk. The primary chunk of a plugin holds its GameFeatureData, so it is never empty.
	if (InChunkId != 0 && !bIsCatchAllChunk && InPackagesInChunk.Num() == 0)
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
		if (!SourceLocTextHelper || CachedLocalizationTargetDataEntry.bSkipChunking)
		{
			continue;
		}

		// Prepare to produce the localization target for this chunk.
		const FChunkedLocalizationTarget& Target = CachedLocalizationTargetDataEntry.LocalizationTarget;

		// The primary output doesn't gain a suffix to make it unique, as it is replacing the offline localization data that is usually staged verbatim.
		// With more than one primary chunk, the pass of chunk 0 writes it, and each primary chunk also gets its own output.
		const bool bIsPrimaryChunk = InChunkId == Target.GetPrimaryOutputChunkId();

		// The primary output holds the text of chunk 0, so chunk 0 writes nothing for a target whose primary output another chunk writes
		if (InChunkId == 0 && !bIsPrimaryChunk)
		{
			continue;
		}

		const TArray<FString> AvailableCulturesToCook = SourceLocTextHelper->GetAllCultures();
		const FString ChunkTargetName = bIsPrimaryChunk ? SourceLocTextHelper->GetTargetName() : TextLocalizationResourceUtil::GetLocalizationTargetNameForChunkId(SourceLocTextHelper->GetTargetName(), InChunkId);
		// Destination roots come from the target's descriptor so plugin-owned targets could be written beside their plugin.
		const FString ChunkTargetContentRoot = Target.ContentDestRoot / ChunkTargetName;
		const FString ChunkTargetMetadataRoot = Target.MetadataDestRoot / ChunkTargetName;

		// Produce a filtered set of data that can be used to produce the LocRes for each chunk
		bool bChunkHasText = false;
		FLocTextHelper ChunkLocTextHelper(ChunkTargetMetadataRoot, FString::Printf(TEXT("%s.manifest"), *ChunkTargetName), FString::Printf(TEXT("%s.archive"), *ChunkTargetName), SourceLocTextHelper->GetNativeCulture(), SourceLocTextHelper->GetForeignCultures(), nullptr);
		ChunkLocTextHelper.LoadAll(ELocTextHelperLoadFlags::Create); // Create the in-memory manifest and archives
		FCriticalSection EnumerateGuard;
		SourceLocTextHelper->EnumerateSourceTextsParallel([this, &Target, InChunkId, bIsPrimaryChunk, bIsCatchAllChunk, SourceLocTextHelper, &bChunkHasText, &ChunkLocTextHelper, &AvailableCulturesToCook, &EnumerateGuard](TSharedRef<FManifestEntry> InManifestEntry)
		{
			for (const FManifestContext& ManifestContext : InManifestEntry->Contexts)
			{
				const TConstArrayView<int32> ContextChunks = GetContextChunks(ManifestContext);
				// The primary output ships in each primary chunk. It thus holds only the text of chunk 0 and the text that is in all
				// primary chunks. The output of a primary chunk does not repeat that text.
				const bool bInPrimaryOutput = UE::LocalizationChunking::Private::IsInPrimaryOutput(Target, ContextChunks);
				const bool bIncludeInChunk = bIsPrimaryChunk
					? bInPrimaryOutput
					: ContextChunks.Contains(InChunkId) && !(bInPrimaryOutput && Target.PrimaryChunks.Contains(InChunkId));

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

		// A chunk file that the chunk assignment does not hold has no container, so the generator drops its text. The
		// primary output replaces the source files of the target, so it is not tested here.
		auto IsChunkFileAssigned = [this, bIsPrimaryChunk](const FString& InFilename)
		{
			return bIsPrimaryChunk || !IsFileAssigned || IsFileAssigned(InFilename);
		};
		if (!IsChunkFileAssigned(ChunkTargetContentRoot / FString::Printf(TEXT("%s.locmeta"), *ChunkTargetName)))
		{
			UE_LOGF(LogLocalizationChunkDataGenerator, Display, "Localization target '%ls' has text for chunk %d, but the chunk assignment does not hold '%ls'. That text is not staged.",
				*SourceLocTextHelper->GetTargetName(), InChunkId, *ChunkTargetName);
			continue;
		}

		// Write only the cultures to cook. The native culture of the target may not be one of them. The runtime loads a chunk
		// only when it has a LocRes for each culture of the primary LocMeta. Thus a chunk with one unassigned LocRes is not written.
		TArray<FString> CulturesToWrite;
		FString UnassignedCulture;
		for (const FString& CultureToCook : AvailableCulturesToCook)
		{
			if (!AllCulturesToCook.Contains(CultureToCook))
			{
				continue;
			}
			if (!IsChunkFileAssigned(ChunkTargetContentRoot / CultureToCook / FString::Printf(TEXT("%s.locres"), *ChunkTargetName)))
			{
				UnassignedCulture = CultureToCook;
				break;
			}
			CulturesToWrite.Add(CultureToCook);
		}
		if (!UnassignedCulture.IsEmpty())
		{
			UE_LOGF(LogLocalizationChunkDataGenerator, Display, "Localization target '%ls' has text for chunk %d, but the chunk assignment does not hold the '%ls' LocRes of '%ls'. That text is not staged.",
				*SourceLocTextHelper->GetTargetName(), InChunkId, *UnassignedCulture, *ChunkTargetName);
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
				bHasErrors = true;
				UE_LOGF(LogLocalizationChunkDataGenerator, Error, "Failed to generate meta-data for localization target '%ls' when chunking localization data.", *ChunkTargetName);
			}
			else
			{
				ChunkLocMeta.CompiledCultures.RemoveAll([&CulturesToWrite](const FString& CompiledCulture)
				{
					return !CulturesToWrite.Contains(CompiledCulture);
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
					if (ChunkLocMeta.SaveToFile(ChunkLocMetaFilename))
					{
						// The primary LocMeta must only declare a chunk whose own LocMeta reached disk, or the runtime drops the whole chunk.
						CachedLocalizationTargetDataEntry.RelativeChunks.AddUnique(InChunkId);
						OutChunkFilenames.Add(MoveTemp(ChunkLocMetaFilename));
					}
					else
					{
						bHasErrors = true;
						UE_LOGF(LogLocalizationChunkDataGenerator, Error, "Failed to write meta-data for localization target '%ls' when chunking localization data.", *ChunkTargetName);
					}
				}
			}
		}

		// Produce the LocRes files for each culture of the chunk target
		for (const FString& CultureToCook : CulturesToWrite)
		{
			FString ChunkLocResFilename = ChunkTargetContentRoot / CultureToCook / FString::Printf(TEXT("%s.locres"), *ChunkTargetName);

			FTextLocalizationResource ChunkLocRes;
			TMap<FName, TSharedRef<FTextLocalizationResource>> UnusedPerPlatformLocRes;
			if (FTextLocalizationResourceGenerator::GenerateLocRes(ChunkLocTextHelper, CultureToCook, CachedLocalizationTargetDataEntry.GenerateLocResFlags, ChunkLocResFilename, ChunkLocRes, UnusedPerPlatformLocRes) && ChunkLocRes.SaveToFile(ChunkLocResFilename))
			{
				OutChunkFilenames.Add(MoveTemp(ChunkLocResFilename));
			}
			else
			{
				bHasErrors = true;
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

	return bAllTargetsSucceed && !bHasErrors;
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
		[](const FChunkedLocalizationTarget& Target) -> bool
		{
			const FString& LocalizationTarget = Target.TargetName;

			// Note: We have to try and load this from the gather config data, as this information is not mirrored in the LocMeta file.
			// The configs of a plugin target can be in the plugin, so its config directory comes first.
			const FString PotentialConfigPaths[] = {
				Target.ConfigDir.IsEmpty() ? FString() : FPaths::Combine(Target.ConfigDir, LocalizationTarget + TEXTVIEW("_Compile.ini")),
				Target.ConfigDir.IsEmpty() ? FString() : FPaths::Combine(Target.ConfigDir, LocalizationTarget + TEXTVIEW(".ini")),
				FPaths::Combine(FPaths::ProjectConfigDir(), TEXTVIEW("Localization"), LocalizationTarget + TEXTVIEW("_Compile.ini")),
				FPaths::Combine(FPaths::ProjectConfigDir(), TEXTVIEW("Localization"), LocalizationTarget + TEXTVIEW(".ini")),
			};

			for (const FString& PotentialConfigPathIt : PotentialConfigPaths)
			{
				if (PotentialConfigPathIt.IsEmpty() || !FPaths::FileExists(PotentialConfigPathIt))
				{
					continue;
				}

				// The config cache keys its files on the normalized path. The config directory of a plugin target is a full path.
				const FString PotentialConfigPath = FConfigCacheIni::NormalizeConfigIniPath(PotentialConfigPathIt);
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
		CachedLocalizationTargetDataEntry.GenerateLocResFlags = DoesTargetAllowStaleTranslations(Target) ? EGenerateLocResFlags::AllowStaleTranslations : EGenerateLocResFlags::None;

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
