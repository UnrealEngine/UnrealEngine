// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Internationalization/LocChunkRegistry.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProperties.h"
#include "Internationalization/TextLocalizationResource.h"
#include "Logging/LogCategory.h"
#include "Logging/LogMacros.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Misc/PathViews.h"
#include "Misc/StringBuilder.h"

DEFINE_LOG_CATEGORY_STATIC(LogChunkedLocalization, Log, All);

namespace UE::Private::LocChunkRegistry
{
	static inline bool ContainsPath(TConstArrayView<FString> InPaths, FStringView InPath)
	{
		return InPaths.ContainsByPredicate([InPath](const FString& Path)
		{
			return InPath.Equals(Path, ESearchCase::IgnoreCase);
		});
	}
}

FString FLocChunkRegistry::NormalizeTargetPath(const FString& InPrimaryTargetPath)
{
	FString NormalizedTargetPath = InPrimaryTargetPath;
	FPaths::NormalizeDirectoryName(NormalizedTargetPath);
	return NormalizedTargetPath;
}

void FLocChunkRegistry::MakeChunkedTargetPath(FStringBuilderBase& OutChunkedTargetPath, FStringView InPrimaryTargetPath, const int32 InChunkId)
{
	const FStringView ParentPath = FPathViews::GetPath(InPrimaryTargetPath);
	if (!ParentPath.IsEmpty())
	{
		OutChunkedTargetPath << ParentPath << TEXT('/');
	}
	TextLocalizationResourceUtil::GetLocalizationTargetNameForChunkId(OutChunkedTargetPath, FPathViews::GetCleanFilename(InPrimaryTargetPath), InChunkId);
}

bool FLocChunkRegistry::IsChunkedTargetDataAvailable(const FRegisteredTarget& InTarget, FStringView InChunkedTargetPath)
{
	TStringBuilder<512> FilePath;
	FilePath << InChunkedTargetPath;
	if (!IFileManager::Get().DirectoryExists(*FilePath))
	{
		return false;
	}

	const FStringView ChunkedTargetName = FPathViews::GetCleanFilename(InChunkedTargetPath);
	FilePath << TEXT('/');
	const int32 TargetPathLen = FilePath.Len();

	FilePath << ChunkedTargetName << TEXT(".locmeta");
	if (!IFileManager::Get().FileExists(*FilePath))
	{
		return false;
	}

	for (const FString& CompiledCulture : InTarget.CompiledCultures)
	{
		FilePath.RemoveSuffix(FilePath.Len() - TargetPathLen);
		FilePath << CompiledCulture << TEXT('/') << ChunkedTargetName << TEXT(".locres");
		if (!IFileManager::Get().FileExists(*FilePath))
		{
			return false;
		}
	}

	return true;
}

void FLocChunkRegistry::AppendChunkedTargetPathIfAvailable(const FString& InPrimaryTargetPath, const FRegisteredTarget& InTarget, const int32 InChunkId, TArray<FString>& OutChunkedTargetPathsToLoad) const
{
	if (InTarget.LoadedChunks.Contains(InChunkId))
	{
		return;
	}

	TStringBuilder<512> ChunkedTargetPath;
	MakeChunkedTargetPath(ChunkedTargetPath, InPrimaryTargetPath, InChunkId);
	if (IsChunkedTargetDataAvailable(InTarget, ChunkedTargetPath))
	{
		OutChunkedTargetPathsToLoad.Emplace(ChunkedTargetPath.ToView());
	}
}

void FLocChunkRegistry::RegisterMountedChunk(const int32 InChunkId)
{
	MountedChunks.Add(InChunkId);
}

void FLocChunkRegistry::GetChunkTargetPathsToLoad(const int32 InChunkId, TArray<FString>& OutChunkTargetPathsToLoad) const
{
	if (const TArray<FString>* PrimaryTargetPaths = ChunkIdToTargetPaths.Find(InChunkId))
	{
		OutChunkTargetPathsToLoad.Reserve(OutChunkTargetPathsToLoad.Num() + PrimaryTargetPaths->Num());
		for (const FString& PrimaryTargetPath : *PrimaryTargetPaths)
		{
			if (const FRegisteredTarget* RegisteredTarget = RegisteredTargets.Find(PrimaryTargetPath))
			{
				AppendChunkedTargetPathIfAvailable(PrimaryTargetPath, *RegisteredTarget, InChunkId, OutChunkTargetPathsToLoad);
			}
		}
	}
}

void FLocChunkRegistry::RegisterChunkedTarget(const FString& InPrimaryTargetPath, TConstArrayView<int32> InRelativeChunks, TArray<FString> InCompiledCultures, TArray<FString>* OutChunkedTargetPathsToLoad)
{
	check(!InRelativeChunks.IsEmpty());

	const FString PrimaryTargetPath = NormalizeTargetPath(InPrimaryTargetPath);

	if (TextLocalizationResourceUtil::GetDisabledLocalizationTargets().Contains(FPaths::GetCleanFilename(PrimaryTargetPath)))
	{
		return;
	}

	FRegisteredTarget& RegisteredTarget = RegisteredTargets.FindOrAdd(PrimaryTargetPath);
	RegisteredTarget.CompiledCultures = MoveTemp(InCompiledCultures);

	for (const int32 ChunkId : InRelativeChunks)
	{
		// A target's primary chunk is never in its own chunks list, and GetLocalizationTargetNameForChunkId
		// leaves these two IDs below unsuffixed; honouring them would alias the primary target and let it be marked
		// loaded, or dropped, as if it were one of its own chunks
		if (ChunkId == 0 || ChunkId == INDEX_NONE)
		{
			continue;
		}

		if (!RegisteredTarget.DeclaredChunks.Contains(ChunkId))
		{
			RegisteredTarget.DeclaredChunks.Add(ChunkId);
			// The check above means this pair cannot already be present, so no need for AddUnique
			ChunkIdToTargetPaths.FindOrAdd(ChunkId).Add(PrimaryTargetPath);
		}

		if (OutChunkedTargetPathsToLoad && MountedChunks.Contains(ChunkId))
		{
			AppendChunkedTargetPathIfAvailable(PrimaryTargetPath, RegisteredTarget, ChunkId, *OutChunkedTargetPathsToLoad);
		}
	}
}

void FLocChunkRegistry::RegisterTargetsFromPaths(TConstArrayView<FString> InPrimaryTargetPaths)
{
	for (const FString& PrimaryTargetPath : InPrimaryTargetPaths)
	{
		if (IsTargetRegistered(PrimaryTargetPath))
		{
			continue;
		}

		const FString TargetName = FPaths::GetCleanFilename(PrimaryTargetPath);

		FTextLocalizationMetaDataResource LocMetaResource;
		if (LocMetaResource.LoadFromFile(PrimaryTargetPath / TargetName + TEXT(".locmeta")))
		{
			if (!LocMetaResource.RelativeChunks.IsEmpty())
			{
				RegisterChunkedTarget(PrimaryTargetPath, LocMetaResource.RelativeChunks, MoveTemp(LocMetaResource.CompiledCultures));
			}
		}
		else
		{
			UE_LOGF(LogChunkedLocalization, Verbose, "Could not read the primary LocMeta for localization target '%ls'; any relative data chunks will not be loaded.", *PrimaryTargetPath);
		}
	}

	ValidateChunkRegistry();
}

void FLocChunkRegistry::UnregisterChunkedTarget(const FString& InPrimaryTargetPath)
{
	const FString PrimaryTargetPath = NormalizeTargetPath(InPrimaryTargetPath);

	FRegisteredTarget RegisteredTarget;
	if (!RegisteredTargets.RemoveAndCopyValue(PrimaryTargetPath, RegisteredTarget))
	{
		return;
	}

	// Keep the reverse lookup in step, and don't leave an empty entry behind for a chunk no target declares
	for (const int32 ChunkId : RegisteredTarget.DeclaredChunks)
	{
		if (TArray<FString>* PrimaryTargetPaths = ChunkIdToTargetPaths.Find(ChunkId))
		{
			PrimaryTargetPaths->Remove(PrimaryTargetPath);
			if (PrimaryTargetPaths->IsEmpty())
			{
				ChunkIdToTargetPaths.Remove(ChunkId);
			}
		}
	}
}

void FLocChunkRegistry::GetMountedChunkTargetPaths(TArray<FString>& OutChunkedTargetPaths) const
{
	TStringBuilder<512> ChunkedTargetPath;
	for (const auto& [TargetPath, TargetInfo] : RegisteredTargets)
	{
		for (const int32 ChunkId : TargetInfo.DeclaredChunks)
		{
			if (!MountedChunks.Contains(ChunkId))
			{
				continue;
			}

			// Each (target, chunk) pair is unique by construction, so no need for AddUnique
			ChunkedTargetPath.Reset();
			MakeChunkedTargetPath(ChunkedTargetPath, TargetPath, ChunkId);
			if (TargetInfo.LoadedChunks.Contains(ChunkId) || IsChunkedTargetDataAvailable(TargetInfo, ChunkedTargetPath))
			{
				OutChunkedTargetPaths.Emplace(ChunkedTargetPath.ToView());
			}
		}
	}
}

void FLocChunkRegistry::MarkChunkedTargetsLoaded(const int32 InChunkId, TConstArrayView<FString> InLoadedChunkTargetPaths)
{
	if (InLoadedChunkTargetPaths.IsEmpty())
	{
		return;
	}

	if (const TArray<FString>* PrimaryTargetPaths = ChunkIdToTargetPaths.Find(InChunkId))
	{
		TStringBuilder<512> ChunkedTargetPath;
		for (const FString& PrimaryTargetPath : *PrimaryTargetPaths)
		{
			if (FRegisteredTarget* RegisteredTarget = RegisteredTargets.Find(PrimaryTargetPath);
				RegisteredTarget && !RegisteredTarget->LoadedChunks.Contains(InChunkId))
			{
				ChunkedTargetPath.Reset();
				MakeChunkedTargetPath(ChunkedTargetPath, PrimaryTargetPath, InChunkId);
				if (UE::Private::LocChunkRegistry::ContainsPath(InLoadedChunkTargetPaths, ChunkedTargetPath))
				{
					RegisteredTarget->LoadedChunks.Add(InChunkId);
				}
			}
		}
	}
}

void FLocChunkRegistry::MarkChunkedTargetsLoaded(const FString& InPrimaryTargetPath, TConstArrayView<FString> InLoadedChunkTargetPaths)
{
	if (InLoadedChunkTargetPaths.IsEmpty())
	{
		return;
	}

	const FString PrimaryTargetPath = NormalizeTargetPath(InPrimaryTargetPath);
	if (FRegisteredTarget* RegisteredTarget = RegisteredTargets.Find(PrimaryTargetPath))
	{
		TStringBuilder<512> ChunkedTargetPath;
		for (const int32 ChunkId : RegisteredTarget->DeclaredChunks)
		{
			if (RegisteredTarget->LoadedChunks.Contains(ChunkId))
			{
				continue;
			}

			ChunkedTargetPath.Reset();
			MakeChunkedTargetPath(ChunkedTargetPath, PrimaryTargetPath, ChunkId);
			if (UE::Private::LocChunkRegistry::ContainsPath(InLoadedChunkTargetPaths, ChunkedTargetPath))
			{
				RegisteredTarget->LoadedChunks.Add(ChunkId);
			}
		}
	}
}

void FLocChunkRegistry::MarkChunkedTargetsLoaded(TConstArrayView<FString> InLoadedChunkTargetPaths)
{
	if (InLoadedChunkTargetPaths.IsEmpty())
	{
		return;
	}

	TStringBuilder<512> ChunkedTargetPath;
	for (auto& [TargetPath, TargetInfo] : RegisteredTargets)
	{
		for (const int32 ChunkId : TargetInfo.DeclaredChunks)
		{
			if (TargetInfo.LoadedChunks.Contains(ChunkId))
			{
				continue;
			}

			ChunkedTargetPath.Reset();
			MakeChunkedTargetPath(ChunkedTargetPath, TargetPath, ChunkId);
			if (UE::Private::LocChunkRegistry::ContainsPath(InLoadedChunkTargetPaths, ChunkedTargetPath))
			{
				TargetInfo.LoadedChunks.Add(ChunkId);
			}
		}
	}
}

void FLocChunkRegistry::ValidateChunkRegistry()
{
	if (bIsChunkTableInvalid)
	{
		return;
	}

	// Chunk declarations only exist in cooked data. An uncooked run legitimately has a primary LocMeta that
	// declares nothing, so warnings would be triggered on every editor launch, in every commandlet, and in the cook's
	// own log, where a build system's log parser would pick it up.
	if (!FPlatformProperties::RequiresCookedData())
	{
		return;
	}

	if (!RegisteredTargets.IsEmpty())
	{
		// At least one target declared its chunks, so the new pipeline is working
		return;
	}

	// A build can legitimately ship no chunked localization data at all - a plain cook, or one where every string
	// landed in the primary chunk - and in that case no chunk pak carrying loc data will ever mount either. Only
	// the combination of "chunks mounted" and "nothing declared" points at a producer that did not run.
	if (MountedChunks.IsEmpty())
	{
		return;
	}

	TArray<FString> ChunkedLocalizationTargets = GetLocalizationTargetsToChunk();
	if (ChunkedLocalizationTargets.IsEmpty())
	{
		// Project didn't set any localization target for chunking, so the behavior is correct
		return;
	}

	bIsChunkTableInvalid = true;
	UE_LOGF(LogChunkedLocalization, Warning, "%d localization target(s) configured for chunking but no primary LocMeta declares any chunk IDs.", ChunkedLocalizationTargets.Num());
}

TArray<FString> FLocChunkRegistry::GetLocalizationTargetsToChunk()
{
	TArray<FString> ChunkedLocalizationTargets;
	GConfig->GetArray(TEXT("/Script/UnrealEd.ProjectPackagingSettings"), TEXT("LocalizationTargetsToChunk"), ChunkedLocalizationTargets, GGameIni);

	const TArray<FString>& DisabledLocalizationTargets = TextLocalizationResourceUtil::GetDisabledLocalizationTargets();
	if (DisabledLocalizationTargets.Num() > 0)
	{
		ChunkedLocalizationTargets.RemoveAll([&DisabledLocalizationTargets](const FString& LocalizationTarget)
		{
			return DisabledLocalizationTargets.Contains(LocalizationTarget);
		});
	}

	return ChunkedLocalizationTargets;
}
