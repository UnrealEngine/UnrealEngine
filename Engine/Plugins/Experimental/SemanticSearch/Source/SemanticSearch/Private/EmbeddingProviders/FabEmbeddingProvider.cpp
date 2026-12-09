// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FabEmbeddingProvider.h"

#include "SemanticSearchModule.h"
#include "Settings/SemanticSearchSettings.h"

namespace UE::SemanticSearch::Private
{

// Supplied by the build target through the SemanticSearchFabBaseUrl property. Empty when not set.
static constexpr const TCHAR* GFabBaseUrl = TEXT(SEMANTICSEARCH_FAB_BASE_URL);
static constexpr const TCHAR* GFabEmbeddingModel = TEXT("text-embedding-3-small");
static constexpr int32 GFabEmbeddingDimension = 512;
static constexpr int32 GFabMaxImageBytes = 1024 * 1024;

bool IsFabConfigured()
{
	return !FStringView(GFabBaseUrl).IsEmpty();
}

static FLociEmbeddingConfig MakeFabConfig()
{
	FLociEmbeddingConfig Config;
	Config.EmbedURL = FString(GFabBaseUrl) + TEXT("/api/ml/embeddings");
	Config.CaptionURL = FString(GFabBaseUrl) + TEXT("/api/ml/tag-and-caption");
	Config.EmbeddingDimension = GFabEmbeddingDimension;
	Config.EmbeddingModelVersion = GFabEmbeddingModel;
	// Fab is a public service that rate limits its callers.
	Config.MaxConcurrentRequestsCap = USemanticSearchSettings::PublicMaxConcurrentRequests;
	return Config;
}

FFabEmbeddingProvider::FFabEmbeddingProvider()
	: FLociEmbeddingProvider(MakeFabConfig())
{
}

uint32 FFabEmbeddingProvider::GetConfigHash() const
{
	uint32 Hash = FCrc::StrCrc32(GFabEmbeddingModel);
	Hash = HashCombine(Hash, static_cast<uint32>(GFabEmbeddingDimension));
	// Combine with a provider hash name to avoid collision with other providers
	Hash = HashCombine(Hash, FCrc::StrCrc32(TEXT("fab")));
	return Hash;
}

void FFabEmbeddingProvider::GenerateCaptionAsync(
	FCaptionRequest&& Request,
	FOnCaptionComplete&& InOnComplete,
	DerivedData::FRequestOwner* RequestOwner)
{
	for (const FAssetMedia& Media : Request.AssetMedia)
	{
		if (Media.MimeType.StartsWith(TEXT("image/")) && Media.Data.Num() > GFabMaxImageBytes)
		{
			FCaptionResponse Response;
			Response.ErrorMessage = FString::Printf(TEXT("Image is %d bytes; Fab captioning accepts at most %d"), Media.Data.Num(), GFabMaxImageBytes);
			Response.FailureReason = EAssetIndexFailureReason::PreProcessor;
			InOnComplete(MoveTemp(Response));
			return;
		}
	}

	FLociEmbeddingProvider::GenerateCaptionAsync(MoveTemp(Request), MoveTemp(InOnComplete), RequestOwner);
}

}
