// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/IEmbeddingProvider.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"

namespace UE::SemanticSearch::Private
{
/**
 *  Remote embedding provider that communicates with MLS backend services.
 *
 *  GenerateCaptionAsync   -> POST caption_url  (multipart/form-data)
 *  GenerateEmbeddingAsync -> POST embed_url    (application/json)
 */
class FRemoteEmbeddingProvider : public IEmbeddingProvider
{
public:
	FRemoteEmbeddingProvider();

	virtual int32 GetEmbeddingDimension() const override;
	virtual void GenerateCaptionAsync(FCaptionRequest&& Request, FOnCaptionComplete&& OnComplete, DerivedData::FRequestOwner* RequestOwner) override;
	virtual void GenerateEmbeddingAsync(const FStringView Text, FOnEmbeddingComplete&& OnComplete, DerivedData::FRequestOwner* RequestOwner) override;

private:
	/** Build multipart/form-data body.*/
	TArray<uint8> BuildMultipartBody(const FCaptionRequest& Request, FString& OutBoundary) const;

	static constexpr const TCHAR* TaskPreset = TEXT("UE_ASSET_TAG_AND_CAPTION_V1");

	FString EmbedURL;
	FString CaptionURL;
	TAtomic<int32> EmbeddingDimension;
};
}
