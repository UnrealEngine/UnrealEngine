// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

/**
 * A single media payload attached to a caption request.
 */
struct SEMANTICSEARCH_API FAssetMedia
{
	/** MIME type: "image/png", "application/json", "audio/mpeg", etc. */
	FString MimeType;

	/** Raw media bytes */
	TArray<uint8> Data;
};

/**
 * Request to generate a caption (and keywords) for an asset.
 * Can include media content and structured metadata.
 */
struct SEMANTICSEARCH_API FCaptionRequest
{
	FString AssetPath;
	FString AssetType;

	/** Asset content — can be combination of images, text, JSON */
	TArray<FAssetMedia> AssetMedia;

	/** Structured metadata (asset dimension, properties, etc.) */
	TSharedPtr<FJsonObject> Metadata;

	/** Content hash for DDC cache key generation */
	FString ContentHash;
};

/**
 * Response from caption generation.
 * Success if ErrorMessage is empty.
 */
struct SEMANTICSEARCH_API FCaptionResponse
{
	FString ErrorMessage;

	FString Caption;

	TArray<FString> Keywords;
};

/**
 * Response from embedding generation.
 * Success if ErrorMessage is empty.
 */
struct SEMANTICSEARCH_API FEmbeddingResponse
{
	FString ErrorMessage;

	TArray<float> Embedding;

	/** Version of the model that generated this embedding */
	FString ModelVersion;
};

/**
 * Delegate for async caption completion
 */
DECLARE_DELEGATE_OneParam(FOnCaptionComplete, const FCaptionResponse&);

/**
 * Delegate for async embedding completion
 */
DECLARE_DELEGATE_OneParam(FOnEmbeddingComplete, const FEmbeddingResponse&);

/**
 * Interface for embedding generation providers.
 * Can support both remote (HTTP API) and local (on-device) implementations.
 */
class SEMANTICSEARCH_API IEmbeddingProvider
{
public:
	virtual ~IEmbeddingProvider() = default;

	/** Embedding vector dimensionality */
	virtual int32 GetEmbeddingDimension() const = 0;

	/**
	 * Generate a caption and keywords for an asset.
	 * Called during indexing to describe the asset content.
	 *
	 * @param Request The caption request with asset media and metadata
	 * @param OnComplete Callback invoked when caption is ready
	 */
	virtual void GenerateCaptionAsync(
		const FCaptionRequest& Request,
		FOnCaptionComplete OnComplete) = 0;

	/**
	 * Generate embedding for a text string.
	 * Called during indexing (with caption text) and at search time (with query text).
	 *
	 * @param Text The text to embed (caption or search query)
	 * @param OnComplete Callback invoked when embedding is ready
	 */
	virtual void GenerateEmbeddingAsync(
		const FString& Text,
		FOnEmbeddingComplete OnComplete) = 0;
};
