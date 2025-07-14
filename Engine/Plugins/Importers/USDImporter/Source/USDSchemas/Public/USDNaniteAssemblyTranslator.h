// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Objects/USDSchemaTranslator.h"

#if USE_USD_SDK && WITH_EDITOR

class USDSCHEMAS_API FUsdNaniteAssemblyTranslator : public FUsdSchemaTranslator
{
	friend class FUsdNaniteAssemblyCreateAssetsTaskChain;

public:
	using Super = FUsdSchemaTranslator;

	using FUsdSchemaTranslator::FUsdSchemaTranslator;

	FUsdNaniteAssemblyTranslator(const FUsdNaniteAssemblyTranslator& Other) = delete;
	FUsdNaniteAssemblyTranslator& operator=(const FUsdNaniteAssemblyTranslator& Other) = delete;

	virtual void CreateAssets() override;
};

#endif	  // #if USE_USD_SDK && WITH_EDITOR
