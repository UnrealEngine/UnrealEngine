// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "TextureSynthesisInputs.h"
#include "UObject/ObjectMacros.h"

#include "StylizedTextureSynthesisTypes.generated.h"

/**
 * The inputs of the stylized model (UStylizedTextureSynthesisConfig): a skin color, a lip color and a face texture index.
 * FTextureModel::StartTextureSynthesisRequestAsync uses the colors as they are and passes FaceTextureIndex as the HF
 * index. The pickers show a stored color at the position IStylizedTextureSynthesisModel::GetPickerPosition finds for it;
 * a color no picker contains is still used as it is.
 *
 * The defaults give a neutral look: each picker's color at the middle of its middle slice (GetPickerColor of slice 18,
 * Tint 0, at 0.5, 0.5; each picker is a box around the mean color of the model characters) and the first face texture.
 */
USTRUCT(BlueprintType)
struct FStylizedTextureSynthesisInputs : public FTextureSynthesisInputsBase
{
	GENERATED_BODY()

	/** The skin color, encoded sRGB; alpha is ignored. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Skin", meta = (HideAlphaChannel))
	FColor SkinColor = FColor(155, 103, 83, 255);

	/** The lip color, encoded sRGB; alpha is ignored. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Lips", meta = (HideAlphaChannel))
	FColor LipColor = FColor(145, 80, 80, 255);

	/**
	 * The face texture whose skin detail is used, as MetaHuman Creator's face texture index: the HF index of the model
	 * character it comes from, 0 to 152 (FTextureModel::GetNumCharacters() - 1; the model names it, e.g. chr_0001 for 0).
	 * The clamp metadata follows the 153 characters of the current model and must change with the model; a request
	 * clamps the index to GetNumCharacters as well.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face Texture", meta = (ClampMin = "0", ClampMax = "152", UIMin = "0", UIMax = "152"))
	int32 FaceTextureIndex = 0;

	bool operator==(const FStylizedTextureSynthesisInputs& InOther) const = default;
};

/** The head layout the stylized model expects of a head (FTextureModel::SetHeadMesh's Expected). */
UENUM(BlueprintType)
enum class EStylizedTextureSynthesisHeadLayout : uint8
{
	/** The layout detected from the head's UVs. */
	Auto,
	/** Only an FNv1 head is accepted. */
	FNv1,
	/** Only an FNv2 head is accepted. */
	FNv2,
};

/** The per-appearance options of the stylized model (UStylizedTextureSynthesisConfig::GetOptionsStruct). */
USTRUCT(BlueprintType)
struct FStylizedTextureSynthesisOptions
{
	GENERATED_BODY()

	/** The head layout a head must have; a head of another layout is refused. Auto accepts FNv1 and FNv2. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Texture Synthesis")
	EStylizedTextureSynthesisHeadLayout HeadLayout = EStylizedTextureSynthesisHeadLayout::Auto;

	bool operator==(const FStylizedTextureSynthesisOptions& InOther) const = default;
};

/**
 * The outputs of the stylized model (UStylizedTextureSynthesisConfig::GetOutputsEnum). A host stores and requests an
 * output by the entry's name ("Albedo"), never by its value.
 */
UENUM(BlueprintType)
enum class EStylizedTextureType : uint8
{
	/** The lit face albedo, BGRA8 sRGB, at the size of the head's layout. */
	Albedo,
};
