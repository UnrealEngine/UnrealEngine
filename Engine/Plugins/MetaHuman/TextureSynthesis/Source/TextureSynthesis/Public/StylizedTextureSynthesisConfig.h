// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/IntPoint.h"
#include "StylizedTextureSynthesisTypes.h"
#include "TextureSynthesisConfig.h"

#include "StylizedTextureSynthesisConfig.generated.h"

#define UE_API TEXTURESYNTHESIS_API

/** What UStylizedTextureSynthesisConfig shows of an imported model: the result of its ValidateModel. */
USTRUCT()
struct FStylizedTextureSynthesisModelInfo
{
	GENERATED_BODY()

	UPROPERTY()
	int32 NumCharacters = 0;

	UPROPERTY()
	TArray<FString> Layouts;

	UPROPERTY()
	int32 SynthesisSize = 0;

	UPROPERTY()
	FIntPoint FNv1TextureSize = FIntPoint::ZeroValue;

	UPROPERTY()
	FIntPoint FNv2TextureSize = FIntPoint::ZeroValue;
};

/**
 * The TS config asset of the stylized model (FTextureModel): the linear skin model with the GPU stylization chain. Its
 * inputs are FStylizedTextureSynthesisInputs, its options FStylizedTextureSynthesisOptions (the head layout) and its
 * outputs EStylizedTextureType (the albedo). The default asset is /TextureSynthesis/DA_StylizedTextureSynthesisConfig.
 */
UCLASS(MinimalAPI, BlueprintType)
class UStylizedTextureSynthesisConfig : public UTextureSynthesisConfig
{
	GENERATED_BODY()

public:
	using UTextureSynthesisConfig::GetOutputs;

	UE_API virtual const UScriptStruct* GetInputsStruct() const override;
	UE_API virtual const UScriptStruct* GetOptionsStruct() const override;
	UE_API virtual const UEnum* GetOutputsEnum() const override;

	/**
	 * Albedo, a BGRA8 sRGB color, at the size of the options' head layout in the imported config; zero for Auto, whose
	 * size follows the head. Options of another struct give no outputs (with a warning).
	 */
	UE_API virtual TArray<FTextureSynthesisOutputInfo> GetOutputs(FConstStructView Options) const override;

	/** A new FTextureModel. */
	UE_API virtual TSharedPtr<UE::TextureSynthesis::ITextureSynthesisModel> CreateModel() const override;

	int32 GetNumCharacters() const
	{
		return NumCharacters;
	}

	int32 GetSynthesisSize() const
	{
		return SynthesisSize;
	}

	/** The output size of Layout in the imported config; zero for Auto or without a model. */
	UE_API FIntPoint GetTextureSize(EStylizedTextureSynthesisHeadLayout Layout) const;

protected:
	/**
	 * FTextureModel::ValidateModelSource (the config, the linear model and every reader of a request of either layout)
	 * and the linear model version this build reads. The model info is an FStylizedTextureSynthesisModelInfo.
	 */
	UE_API virtual bool ValidateModel(const UE::TextureSynthesis::IResourceSource& Source, FString& OutModelVersion, FInstancedStruct& OutModelInfo,
		FString& OutError) const override;
	UE_API virtual void SetModelInfo(FConstStructView InModelInfo) override;

private:
	/** Characters of the linear model: the HF index range. */
	UPROPERTY(VisibleAnywhere, Category = "Model")
	int32 NumCharacters = 0;

	/** The head layouts of the config with their output size. */
	UPROPERTY(VisibleAnywhere, Category = "Model")
	TArray<FString> Layouts;

	/** Size of the synthesized albedo before the GPU chain. */
	UPROPERTY(VisibleAnywhere, Category = "Model")
	int32 SynthesisSize = 0;

	/** The output size of an FNv1 head. */
	UPROPERTY(VisibleAnywhere, Category = "Model")
	FIntPoint FNv1TextureSize = FIntPoint::ZeroValue;

	/** The output size of an FNv2 head. */
	UPROPERTY(VisibleAnywhere, Category = "Model")
	FIntPoint FNv2TextureSize = FIntPoint::ZeroValue;

};

#undef UE_API
