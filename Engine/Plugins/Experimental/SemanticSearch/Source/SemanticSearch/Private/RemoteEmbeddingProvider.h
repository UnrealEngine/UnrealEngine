// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/IEmbeddingProvider.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"

/**
 * Remote embedding provider that communicates with a Python backend.
 *
 *   GenerateCaptionAsync   -> POST /v1/caption  (multipart/form-data)
 *   GenerateEmbeddingAsync -> POST /v1/embed    (application/json)
 */
class FRemoteEmbeddingProvider : public IEmbeddingProvider
{
public:
	/** If no URL provided, reads from Engine/Restricted/NotForLicensees/Config/SemanticSearch.json */
	explicit FRemoteEmbeddingProvider(const FString& InBaseURL = FString());

	//--- IEmbeddingProvider ---
	virtual int32 GetEmbeddingDimension() const override;
	virtual void GenerateCaptionAsync(const FCaptionRequest& Request, FOnCaptionComplete OnComplete) override;
	virtual void GenerateEmbeddingAsync(const FString& Text, FOnEmbeddingComplete OnComplete) override;

	FString GetBaseURL() const { return BaseURL; }

private:
	/** Build multipart/form-data body. Sets OutBoundary for Content-Type header. */
	TArray<uint8> BuildMultipartBody(const FCaptionRequest& Request, FString& OutBoundary) const;

	FString BaseURL;
	TAtomic<int32> EmbeddingDimension;
};
