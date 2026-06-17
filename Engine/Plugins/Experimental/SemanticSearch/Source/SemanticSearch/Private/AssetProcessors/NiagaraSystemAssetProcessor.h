// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/IAssetProcessor.h"

namespace UE::SemanticSearch::Private
{

// Registry-only processor for Niagara systems. Captions from asset-registry metadata plus a
// placeholder media blob, never loading the asset, so it stays on the fast path.
class FNiagaraSystemProcessor : public IAssetProcessor
{
public:
	constexpr virtual FStringView GetProcessSubBucketName() const override
	{
		return TEXTVIEW("FNiagaraSystemProcessor");
	}

	virtual UClass& GetSupportedClass() const override;
	virtual bool SupportDerivedClasses() const override;
	virtual TSharedPtr<FJsonObject> GetMetadata(const TSharedRef<const FAssetData>& InAsset) const override;
	virtual void GenerateCaptionRequest(const TSharedRef<const FAssetData>& InAsset, bool bUseSlowPath, DerivedData::FRequestOwner& RequestOwner, FOnRequestComplete OnRequestComplete) const override;
};

}
