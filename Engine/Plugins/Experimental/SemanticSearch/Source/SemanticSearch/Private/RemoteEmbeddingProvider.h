// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/IEmbeddingProvider.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"

namespace UE::SemanticSearch::Private
{
/**
 *  Remote embedding provider that communicates with Python backend.
 *
 *  GenerateCaptionAsync   -> POST /v1/caption  (multipart/form-data)
 *  GenerateEmbeddingAsync -> POST /v1/embed    (application/json)
 */
class FRemoteEmbeddingProvider : public IEmbeddingProvider
{
public:
	explicit FRemoteEmbeddingProvider(const FString& InBaseURL = FString());

	virtual int32 GetEmbeddingDimension() const override;
	virtual void GenerateCaptionAsync(FCaptionRequest&& Request, FOnCaptionComplete&& OnComplete, DerivedData::FRequestOwner* RequestOwner) override;
	virtual void GenerateEmbeddingAsync(const FStringView Text, FOnEmbeddingComplete&& OnComplete, DerivedData::FRequestOwner* RequestOwner) override;

	FString GetBaseURL() const { return BaseURL; }

private:
	/** Build multipart/form-data body.*/
	TArray<uint8> BuildMultipartBody(const FCaptionRequest& Request, FString& OutBoundary) const;

	FString BaseURL;
	TAtomic<int32> EmbeddingDimension;
};
}
