// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Interfaces/IEmbeddingProvider.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "SemanticHttpUtils.h"

namespace UE::SemanticSearch::Private
{

/** Path to the Restricted SemanticSearch.json that configures the Loci provider. */
FString GetLociConfigPath();

/** Per-media-type model parameters, loaded from the "models" section of SemanticSearch.json. */
struct FLociModelParams
{
	FString ModelName;
	TOptional<double> Temperature;
	TOptional<double> TopP;
};

/** Configuration for Loci embedding/captioning services, loaded from SemanticSearch.json. */
struct FLociEmbeddingConfig
{
	FString EmbedURL;
	FString CaptionURL;
	int32 EmbeddingDimension = 0;
	FString CaptionModelVersion;
	FString EmbeddingModelVersion;
	TMap<FString, FLociModelParams> Models;

	/** If > 0, caps the concurrent caption and embedding requests below the settings. */
	int32 MaxConcurrentRequestsCap = 0;

	/** Compute a hash from the embedding model version and dimension. */
	uint32 GetHash() const;
};

/**
 *  Embedding provider that communicates with Epic-internal MLS backend services
 *
 *  GenerateCaptionAsync   -> POST caption_url  (multipart/form-data)
 *  GenerateEmbeddingAsync -> POST embed_url    (application/json)
 */
class FLociEmbeddingProvider : public IEmbeddingProvider
{
public:
	/** Reads the configuration from the Restricted SemanticSearch.json. */
	FLociEmbeddingProvider();

	/** For services that use the same API as Loci with their own configuration (see FFabEmbeddingProvider). */
	explicit FLociEmbeddingProvider(FLociEmbeddingConfig InConfig);

	virtual int32 GetEmbeddingDimension() const override;
	virtual void GenerateCaptionAsync(FCaptionRequest&& Request, FOnCaptionComplete&& OnComplete, DerivedData::FRequestOwner* RequestOwner) override;
	virtual void GenerateEmbeddingAsync(const FStringView Text, FOnEmbeddingComplete&& OnComplete, DerivedData::FRequestOwner* RequestOwner) override;

	/** Returns a hash derived from the embedding model version and dimension. */
	uint32 GetConfigHash() const override;

	/** Cancel all pending requests in both caption and embedding queues. */
	void CancelAllPendingRequests() override;

private:
	/** Build multipart/form-data body.*/
	TArray<uint8> BuildMultipartBody(const FCaptionRequest& Request, const FString& TaskPreset, FString& OutBoundary) const;

	/** Maps a model key ("Audio"/"Video") to the task preset used for that media type. */
	static const TMap<FString, FString> TaskPresetMap;

	/** Task preset used when the request's media doesn't match an entry in TaskPresetMap (e.g. plain image). */
	static constexpr const TCHAR* DefaultTaskPreset = TEXT("UE_ASSET_TAG_AND_CAPTION_V1");

	FLociEmbeddingConfig Config;
	FSemanticHttpClient HttpClient;
};
}
