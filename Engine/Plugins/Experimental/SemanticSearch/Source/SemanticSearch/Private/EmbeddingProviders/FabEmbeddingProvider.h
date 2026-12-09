// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "LociEmbeddingProvider.h"

namespace UE::SemanticSearch::Private
{

/** True when the build target supplied a Fab backend URL. */
bool IsFabConfigured();

/**
 *  Embedding provider that calls the public Fab ML API, which uses the same requests and responses as Loci.
 *
 *  GenerateCaptionAsync   -> POST {BaseUrl}/api/ml/tag-and-caption  (multipart/form-data)
 *  GenerateEmbeddingAsync -> POST {BaseUrl}/api/ml/embeddings       (application/json)
 */
class FFabEmbeddingProvider : public FLociEmbeddingProvider
{
public:
	FFabEmbeddingProvider();

	virtual void GenerateCaptionAsync(FCaptionRequest&& Request, FOnCaptionComplete&& OnComplete, DerivedData::FRequestOwner* RequestOwner) override;
	virtual uint32 GetConfigHash() const override;
};

}
