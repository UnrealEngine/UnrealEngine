// Copyright Epic Games, Inc. All Rights Reserved.

#include "TextureBuildConversionCommandlet.h"

#include "Algo/Sort.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/StaticArray.h"
#include "Containers/UnrealString.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheInterface.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataCacheReplay.h"
#include "Engine/Texture.h"
#include "HAL/FileManager.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Logging/LogMacros.h"
#include "Misc/Crc.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RenderCooker/TextureBuildConversionTools.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogTextureBuildConversionCommandlet, Log, All);

namespace UE::TextureBuildConversionCommandlet
{

using namespace UE::DerivedData;
using namespace UE::TextureDerivedData;

/** Collects the legacy texture cache keys of a replay and the textures that they were requested for. */
class FLegacyTextureReplayReader final : public ICacheReplayReader
{
public:
	TSet<FCacheKey> Keys;
	TSet<FString> TexturePaths;

	virtual void Read(TConstArrayView<FCachePutRequest> Requests, TConstArrayView<FCachePutResponse> Responses, EPriority Priority) override
	{
	}

	virtual void Read(TConstArrayView<FCacheGetRequest> Requests, TConstArrayView<FCacheGetResponse> Responses, EPriority Priority) override
	{
	}

	virtual void Read(TConstArrayView<FCachePutValueRequest> Requests, TConstArrayView<FCachePutValueResponse> Responses, EPriority Priority) override
	{
		for (const FCachePutValueRequest& Request : Requests)
		{
			Add(Request.Name, Request.Key);
		}
	}

	virtual void Read(TConstArrayView<FCacheGetValueRequest> Requests, TConstArrayView<FCacheGetValueResponse> Responses, EPriority Priority) override
	{
		for (const FCacheGetValueRequest& Request : Requests)
		{
			Add(Request.Name, Request.Key);
		}
	}

	virtual void Read(TConstArrayView<FCacheGetChunkRequest> Requests, TConstArrayView<FCacheGetChunkResponse> Responses, EPriority Priority) override
	{
	}

private:
	void Add(FStringView Name, const FCacheKey& Key)
	{
		if (Key.Bucket != LegacyTextureBucket)
		{
			return;
		}
		Keys.Add(Key);
		// Requests for parts of a texture are named with the texture path and a bracketed suffix.
		if (const int32 SuffixIndex = UE::String::FindFirst(Name, TEXTVIEW(" [")); SuffixIndex != INDEX_NONE)
		{
			Name.LeftInline(SuffixIndex);
		}
		TexturePaths.Emplace(Name);
	}

	const FCacheBucket LegacyTextureBucket{ANSITEXTVIEW("LegacyTEXTURE")};
};

static void FindReplayFiles(const FString& ReplayArgument, TArray<FString>& OutReplayFiles)
{
	TArray<FString> ReplayPaths;
	// Not the + that separates platforms and textures, because file paths can contain it.
	ReplayArgument.ParseIntoArray(ReplayPaths, TEXT(";"));
	for (const FString& ReplayPath : ReplayPaths)
	{
		if (IFileManager::Get().DirectoryExists(*ReplayPath))
		{
			IFileManager::Get().FindFilesRecursive(OutReplayFiles, *ReplayPath, TEXT("*.ddr"), /*Files*/ true, /*Directories*/ false, /*bClearFileNames*/ false);
		}
		else
		{
			OutReplayFiles.Add(ReplayPath);
		}
	}
}

/** Returns whether a texture is in the sample. The same textures are sampled on every run and for every platform. */
static bool IsInSample(const FString& TexturePath, double SampleRatePercent)
{
	constexpr uint32 SampleBuckets = 10000;
	return (FCrc::StrCrc32(*TexturePath.ToLower()) % SampleBuckets) < static_cast<uint32>(SampleRatePercent * (SampleBuckets / 100));
}

template <typename ResultType>
struct TResultCounts
{
	TStaticArray<int32, static_cast<int32>(ResultType::Count)> Counts{InPlace, 0};

	void Add(TConstArrayView<ResultType> Results)
	{
		for (ResultType Result : Results)
		{
			++Counts[static_cast<int32>(Result)];
		}
	}

	int32 Get(ResultType Result) const
	{
		return Counts[static_cast<int32>(Result)];
	}

	FString ToString() const
	{
		TStringBuilder<256> Builder;
		for (int32 ResultIndex = 0; ResultIndex < Counts.Num(); ++ResultIndex)
		{
			Builder << (ResultIndex ? TEXTVIEW(", ") : TEXTVIEW("")) << LexToString(static_cast<ResultType>(ResultIndex)) << TEXTVIEW("=") << Counts[ResultIndex];
		}
		return Builder.ToString();
	}
};

} // UE::TextureBuildConversionCommandlet

int32 UTextureBuildConversionCommandlet::Main(const FString& Params)
{
	using namespace UE::DerivedData;
	using namespace UE::TextureDerivedData;
	using namespace UE::TextureBuildConversionCommandlet;

	const bool bCopy = FParse::Param(*Params, TEXT("Copy"));
	const bool bVerify = FParse::Param(*Params, TEXT("Verify"));
	if (bCopy == bVerify)
	{
		UE_LOGF(LogTextureBuildConversionCommandlet, Error, "Specify exactly one of -Copy and -Verify.");
		return 1;
	}

	const TArray<ITargetPlatform*>& TargetPlatforms = GetTargetPlatformManagerRef().GetActiveTargetPlatforms();
	FString TargetPlatformArgument;
	TArray<FString> TargetPlatformNames;
	if (FParse::Value(*Params, TEXT("TargetPlatform="), TargetPlatformArgument))
	{
		TargetPlatformArgument.ParseIntoArray(TargetPlatformNames, TEXT("+"));
	}
	// The target platform manager drops the names that it does not know as long as it knows one of them.
	const bool bAllPlatforms = TargetPlatformArgument.Equals(TEXT("All"), ESearchCase::IgnoreCase);
	if (TargetPlatforms.IsEmpty() || (!bAllPlatforms && TargetPlatforms.Num() != TargetPlatformNames.Num()))
	{
		UE_LOGF(LogTextureBuildConversionCommandlet, Error, "-TargetPlatform=%ls names %d platforms and %d of them are available.", *TargetPlatformArgument, TargetPlatformNames.Num(), TargetPlatforms.Num());
		return 1;
	}

	if (bVerify)
	{
		// Both builds store what they build, so verification must not be able to reach a cache that anything else uses.
		// The cache must also start empty, because the legacy build reads back the mips that it stores and the cache
		// keeps a value that it already has.
		const FStringView GraphName = GetDerivedDataCacheRef().GetGraphName();
		if (GraphName != TEXTVIEW("Cold"))
		{
			UE_LOGF(LogTextureBuildConversionCommandlet, Error, "-Verify requires an empty standalone local cache and the cache graph is '%.*ls'. Run with -DDC=Cold.", GraphName.Len(), GraphName.GetData());
			return 1;
		}
	}

	FLegacyTextureReplayReader Replay;
	FString ReplayArgument;
	const bool bHasReplay = FParse::Value(*Params, TEXT("Replay="), ReplayArgument);
	if (bHasReplay)
	{
		TArray<FString> ReplayFiles;
		FindReplayFiles(ReplayArgument, ReplayFiles);
		if (ReplayFiles.IsEmpty())
		{
			UE_LOGF(LogTextureBuildConversionCommandlet, Error, "No replay files found in '%ls'.", *ReplayArgument);
			return 1;
		}
		for (const FString& ReplayFile : ReplayFiles)
		{
			if (!ReadReplayFromFile(Replay, *ReplayFile))
			{
				UE_LOGF(LogTextureBuildConversionCommandlet, Error, "Failed to read replay '%ls'.", *ReplayFile);
				return 1;
			}
			UE_LOGF(LogTextureBuildConversionCommandlet, Display, "Read replay '%ls': %d legacy texture keys for %d textures so far.", *ReplayFile, Replay.Keys.Num(), Replay.TexturePaths.Num());
		}
	}
	else if (bCopy)
	{
		UE_LOGF(LogTextureBuildConversionCommandlet, Error, "-Copy requires -Replay=.");
		return 1;
	}

	TArray<FString> TexturePaths;
	FString TexturesArgument;
	const bool bHasTextures = FParse::Value(*Params, TEXT("Textures="), TexturesArgument);
	if (bHasTextures)
	{
		TexturesArgument.ParseIntoArray(TexturePaths, TEXT("+"));
	}
	else if (bHasReplay)
	{
		TexturePaths = Replay.TexturePaths.Array();
	}
	else
	{
		IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
		AssetRegistry.SearchAllAssets(/*bSynchronousSearch*/ true);
		// Resolve each asset's class rather than filter by class path, because saved assets can name a texture class by a path that has since been redirected.
		AssetRegistry.EnumerateAllAssets([&TexturePaths](const FAssetData& Asset)
		{
			if (const UClass* AssetClass = Asset.GetClass(EResolveClass::Yes); AssetClass && AssetClass->IsChildOf<UTexture>())
			{
				TexturePaths.Add(Asset.GetObjectPathString());
			}
			return true;
		});
	}
	if (TexturePaths.IsEmpty())
	{
		UE_LOGF(LogTextureBuildConversionCommandlet, Error, "Found no textures to process.");
		return 1;
	}

	double SampleRatePercent = 100.0;
	FParse::Value(*Params, TEXT("SampleRate="), SampleRatePercent);
	int32 MaxTextures = MAX_int32;
	FParse::Value(*Params, TEXT("MaxTextures="), MaxTextures);
	if (!(SampleRatePercent >= 0.01 && SampleRatePercent <= 100.0) || MaxTextures <= 0)
	{
		UE_LOGF(LogTextureBuildConversionCommandlet, Error, "-SampleRate= must be at least 0.01 and at most 100, and -MaxTextures= must be above 0.");
		return 1;
	}
	if (SampleRatePercent < 100.0)
	{
		TexturePaths.RemoveAll([SampleRatePercent](const FString& TexturePath) { return !IsInSample(TexturePath, SampleRatePercent); });
	}
	if (TexturePaths.IsEmpty())
	{
		UE_LOGF(LogTextureBuildConversionCommandlet, Error, "The sample has no textures. Raise -SampleRate=.");
		return 1;
	}
	Algo::Sort(TexturePaths);
	if (TexturePaths.Num() > MaxTextures)
	{
		TexturePaths.SetNum(MaxTextures);
	}
	UE_LOGF(LogTextureBuildConversionCommandlet, Display, "Processing %d textures for %d platforms.", TexturePaths.Num(), TargetPlatforms.Num());

	TOptional<FTextureLegacyCacheCopier> Copier;
	if (bCopy)
	{
		Copier.Emplace();
		if (!Copier->CanCopy())
		{
			UE_LOGF(LogTextureBuildConversionCommandlet, Error, "Another build worker executor is active, so texture builds would not take the legacy cache data. Run without remote or local worker execution.");
			return 1;
		}
	}
	const ETextureCacheCopyOverwrite Overwrite = FParse::Param(*Params, TEXT("Overwrite")) ? ETextureCacheCopyOverwrite::Yes : ETextureCacheCopyOverwrite::No;
	const auto WasLegacyKeyRequested = [&Replay](const FCacheKey& LegacyKey) { return Replay.Keys.Contains(LegacyKey); };

	TResultCounts<ETextureCacheCopyResult> CopyCounts;
	TResultCounts<ETextureBuildCompareResult> CompareCounts;
	int32 NumNotLoaded = 0;
	int32 NumWithoutRequestedFormat = 0;
	int32 NumProcessed = 0;
	TArray<ETextureBuildCompareResult> CompareResults;
	TArray<const ITargetPlatform*, TInlineAllocator<8>> TexturePlatforms;

	const auto OnTextureCopied = [&CopyCounts, &NumWithoutRequestedFormat](const UTexture& Texture, TConstArrayView<ETextureCacheCopyResult> CopyResults)
	{
		CopyCounts.Add(CopyResults);
		UE_LOGF(LogTextureBuildConversionCommandlet, Verbose, "Texture '%ls': %ls", *Texture.GetPathName(),
			*FString::JoinBy(CopyResults, TEXT(", "), [](ETextureCacheCopyResult Result) { return LexToString(Result); }));
		// The replay named the texture, so it has a key for at least one of its formats unless the key that
		// the texture computes has changed since the replay was recorded.
		if (!CopyResults.IsEmpty() && !CopyResults.ContainsByPredicate([](ETextureCacheCopyResult Result) { return Result != ETextureCacheCopyResult::NotRequested; }))
		{
			++NumWithoutRequestedFormat;
			UE_LOGF(LogTextureBuildConversionCommandlet, Verbose, "The replay has none of the legacy cache keys of texture '%ls'.", *Texture.GetPathName());
		}
	};

	constexpr int32 TexturesPerBatch = 64;
	constexpr int32 BatchesPerProgressLog = 16;
	const TConstArrayView<FString> AllTexturePaths(TexturePaths);
	for (int32 BatchIndex = 0; BatchIndex * TexturesPerBatch < AllTexturePaths.Num(); ++BatchIndex)
	{
		for (const FString& TexturePath : AllTexturePaths.Mid(BatchIndex * TexturesPerBatch, TexturesPerBatch))
		{
			++NumProcessed;
			UTexture* Texture = LoadObject<UTexture>(nullptr, *TexturePath, nullptr, LOAD_NoWarn | LOAD_Quiet);
			if (!Texture)
			{
				++NumNotLoaded;
				UE_LOGF(LogTextureBuildConversionCommandlet, Verbose, "Failed to load texture '%ls'.", *TexturePath);
				continue;
			}

			TexturePlatforms.Reset();
			for (const ITargetPlatform* TargetPlatform : TargetPlatforms)
			{
				if (Texture->CanBuildPlatformData(TargetPlatform))
				{
					TexturePlatforms.Add(TargetPlatform);
				}
			}
			if (bCopy)
			{
				Copier->AddTexture(*Texture, TexturePlatforms, WasLegacyKeyRequested);
				continue;
			}
			for (const ITargetPlatform* TargetPlatform : TexturePlatforms)
			{
				CompareTextureBuildConversion(*Texture, *TargetPlatform, CompareResults);
				CompareCounts.Add(CompareResults);
			}
		}

		if (bCopy)
		{
			Copier->CopyAddedTextures(Overwrite, OnTextureCopied);
		}
		// Unloads the textures of the batch, which the copier requires before it is given more.
		CollectGarbage(RF_NoFlags);
		if ((BatchIndex + 1) % BatchesPerProgressLog == 0)
		{
			UE_LOGF(LogTextureBuildConversionCommandlet, Display, "Processed %d of %d textures. %ls", NumProcessed, TexturePaths.Num(), bCopy ? *CopyCounts.ToString() : *CompareCounts.ToString());
		}
	}

	UE_LOGF(LogTextureBuildConversionCommandlet, Display, "Processed %d textures.", NumProcessed);
	// A replay can name textures that are not assets, but a texture that was asked for by name has to load.
	bool bFailed = false;
	if (NumNotLoaded && bHasTextures)
	{
		UE_LOGF(LogTextureBuildConversionCommandlet, Error, "%d of the textures in -Textures= could not be loaded.", NumNotLoaded);
		bFailed = true;
	}
	else if (NumNotLoaded)
	{
		UE_LOGF(LogTextureBuildConversionCommandlet, Warning, "%d textures could not be loaded and were skipped. Run with -LogCmds=\"LogTextureBuildConversionCommandlet Verbose\" to list them.", NumNotLoaded);
	}
	if (bCopy)
	{
		UE_LOGF(LogTextureBuildConversionCommandlet, Display, "Copy results by texture format: %ls", *CopyCounts.ToString());
		if (NumWithoutRequestedFormat)
		{
			UE_LOGF(LogTextureBuildConversionCommandlet, Warning, "%d textures that the replay names have no legacy cache key in it and were not copied. Their keys differ from the ones that the replay recorded.", NumWithoutRequestedFormat);
		}
		if (const int32 NumMissing = CopyCounts.Get(ETextureCacheCopyResult::LegacyDataMissing))
		{
			UE_LOGF(LogTextureBuildConversionCommandlet, Warning, "%d texture formats have no complete legacy cache data to copy, so a cook using texture build functions will build them.", NumMissing);
		}
		const int32 NumFailed = CopyCounts.Get(ETextureCacheCopyResult::Failed);
		const int32 NumDifferent = CopyCounts.Get(ETextureCacheCopyResult::PresentButDifferent);
		if (NumFailed || NumDifferent)
		{
			UE_LOGF(LogTextureBuildConversionCommandlet, Error, "%d texture formats failed to copy and %d have build cache records that differ from the legacy cache. Use -Overwrite to replace those.", NumFailed, NumDifferent);
			bFailed = true;
		}
		return bFailed ? 1 : 0;
	}

	UE_LOGF(LogTextureBuildConversionCommandlet, Display, "Verify results by texture format: %ls", *CompareCounts.ToString());
	if (const int32 NumNondeterministic = CompareCounts.Get(ETextureBuildCompareResult::Nondeterministic))
	{
		UE_LOGF(LogTextureBuildConversionCommandlet, Warning, "%d texture formats built differently twice with their build functions, so they could not be compared with the legacy build.", NumNondeterministic);
	}
	const int32 NumFailed = CompareCounts.Get(ETextureBuildCompareResult::Failed);
	const int32 NumDifferent = CompareCounts.Get(ETextureBuildCompareResult::Different);
	if (NumFailed || NumDifferent)
	{
		UE_LOGF(LogTextureBuildConversionCommandlet, Error, "%d texture formats failed to build and %d built differently with the legacy build and with their build functions.", NumFailed, NumDifferent);
		bFailed = true;
	}
	return bFailed ? 1 : 0;
}
