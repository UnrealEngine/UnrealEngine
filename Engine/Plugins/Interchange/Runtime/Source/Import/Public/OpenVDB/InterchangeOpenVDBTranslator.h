// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterchangeTranslatorBase.h"
#include "Volume/InterchangeVolumePayloadInterface.h"

#include "UObject/ObjectMacros.h"

#include "InterchangeOpenVDBTranslator.generated.h"

namespace UE::Interchange
{
	struct FVolumePayloadData;
	struct FVolumePayloadKey;
}
namespace UE::InterchangeOpenVDBTranslator::Private
{
	class UInterchangeOpenVDBTranslatorImpl;
}

UCLASS(BlueprintType, editinlinenew, MinimalAPI)
class UInterchangeOpenVDBTranslatorSettings : public UInterchangeTranslatorSettings
{
	GENERATED_BODY()

public:
	/**
	 * Whether we should search the same folder of the translated file for other .vdb files whose file names differ from it
	 * only by a numbered suffix (e.g. "Tornado_0001.vdb, Tornado_0002.vdb, etc.), and translate those too.
	 *
	 * This is useful if you intend on importing an animated SparseVolumeTexture.
	 */
	UPROPERTY(EditAnywhere, Category = "OpenVDB Translator")
	bool bTranslateAdjacentNumberedFiles;

	/**
	 * Identifier set on the generated volume nodes (via SetCustomAnimationID) if they are part of an animation, to identify said animation.
	 * Volume nodes that share the same AnimationID belong to the same volume animation.
	 * This can be left empty to have an ID automatically generated, or can be set to something to force it to that value.
	 */
	UPROPERTY()
	FString AnimationID;

public:
	UInterchangeOpenVDBTranslatorSettings();
};

UCLASS(BlueprintType)
class UInterchangeOpenVDBTranslator
	: public UInterchangeTranslatorBase
	, public IInterchangeVolumePayloadInterface
{
	GENERATED_BODY()

public:
	UInterchangeOpenVDBTranslator();

	/** Begin UInterchangeTranslatorBase interface */
	virtual EInterchangeTranslatorType GetTranslatorType() const override;
	virtual EInterchangeTranslatorAssetType GetSupportedAssetTypes() const override;
	virtual TArray<FString> GetSupportedFormats() const override;
	virtual bool Translate(UInterchangeBaseNodeContainer& BaseNodeContainer) const override;
	virtual void ReleaseSource() override;
	virtual UInterchangeTranslatorSettings* GetSettings() const override;
	virtual void SetSettings(const UInterchangeTranslatorSettings* InterchangeTranslatorSettings) override;
	/** End UInterchangeTranslatorBase interface */

	/** Begin Interchange payload interfaces */
	virtual TOptional<UE::Interchange::FVolumePayloadData> GetVolumePayloadData(const UE::Interchange::FVolumePayloadKey& PayloadKey) const override;
	/** End Interchange payload interfaces */

private:
	TUniquePtr<UE::InterchangeOpenVDBTranslator::Private::UInterchangeOpenVDBTranslatorImpl> Impl;

	UPROPERTY(Transient, DuplicateTransient)
	mutable TObjectPtr<UInterchangeOpenVDBTranslatorSettings> TranslatorSettings = nullptr;
};
