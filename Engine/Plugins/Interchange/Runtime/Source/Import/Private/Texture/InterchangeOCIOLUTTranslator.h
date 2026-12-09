// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InterchangeTranslatorBase.h"
#include "Texture/InterchangeSlicedTexturePayloadData.h"
#include "Texture/InterchangeSlicedTexturePayloadInterface.h"

#include "InterchangeOCIOLUTTranslator.generated.h"

#define UE_API INTERCHANGEIMPORT_API

/** Imports standalone 3D .cube LUTs with ACEScct/AP1 input and output over the [0,1] input domain. */
UCLASS(MinimalAPI, BlueprintType)
class UInterchangeOCIOLUTTranslator : public UInterchangeTranslatorBase, public IInterchangeSlicedTexturePayloadInterface
{
	GENERATED_BODY()

public:
	UE_API virtual TArray<FString> GetSupportedFormats() const override;
	virtual EInterchangeTranslatorAssetType GetSupportedAssetTypes() const override { return EInterchangeTranslatorAssetType::Textures; }
	UE_API virtual bool CanImportSourceData(const UInterchangeSourceData* InSourceData) const override;
	UE_API virtual bool Translate(UInterchangeBaseNodeContainer& BaseNodeContainer) const override;
	UE_API virtual TOptional<UE::Interchange::FImportSlicedImage> GetSlicedTexturePayloadData(const FString& PayloadKey, TOptional<FString>& AlternateTexturePath) const override;

private:
	/** Header grid size, used to detect source dimension changes before fetching the payload. */
	mutable int32 TranslatedGridSize = 0;
};

#undef UE_API
