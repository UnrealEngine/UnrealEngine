// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetaHumanTypes.h"

#include "MetaHumanCharacterSkin.generated.h"

USTRUCT(BlueprintType)
struct FMetaHumanCharacterSkinProperties
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Skin", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float U = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Skin", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float V = 0.5f;

	UPROPERTY(VisibleAnywhere, Category = "Skin")
	FVector3f BodyBias = {74.f, 28.f, 15.f};

	UPROPERTY(VisibleAnywhere, Category = "Skin")
	FVector3f BodyGain = {30.f, 10.f, 5.f};

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Skin")
	bool bShowTopUnderwear = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Skin", meta = (UIMin = "0", UIMax = "8", ClampMin = "0", ClampMax = "8"))
	int32 BodyTextureIndex = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Skin", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	int32 FaceTextureIndex = 0;

	// Roughness UI Multiply. Range from 0.85 to 1.15
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Skin", meta = (UIMin = "0", UIMax = "1", ClampMin = "0.85", ClampMax = "1.15"))
	float Roughness = 1.06f;

	// Palm Props
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hands & Feet", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float PalmLightness = 0.75f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hands & Feet", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float PalmTint = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hands & Feet", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "0.5"))
	float PalmCavityDarkness = 0.15f;

	// Fingernail Props
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hands & Feet")
	FLinearColor FingernailTintColor = FLinearColor{ 0.083333f, 0.f, 0.004665f, 1.f };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hands & Feet", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float FingernailTintIntensity = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hands & Feet", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float FingernailMetallic = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hands & Feet", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float FingernailRoughness = 0.5f;

	// Toenail Props
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hands & Feet")
	FLinearColor ToenailTintColor = FLinearColor{ 0.083333f, 0.f, 0.004665f, 1.f };

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hands & Feet", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float ToenailTintIntensity = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hands & Feet", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float ToenailMetallic = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Hands & Feet", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float ToenailRoughness = 0.5f;

	METAHUMANCHARACTER_API bool operator==(const FMetaHumanCharacterSkinProperties& InOther) const;
	METAHUMANCHARACTER_API bool operator!=(const FMetaHumanCharacterSkinProperties& InOther) const;
};

UENUM()
enum class EMetaHumanCharacterFrecklesMask : uint8
{
	None,
	Type1,
	Type2,
	Type3,

	Count UMETA(Hidden)
};
ENUM_RANGE_BY_COUNT(EMetaHumanCharacterFrecklesMask, EMetaHumanCharacterFrecklesMask::Count);

USTRUCT(BlueprintType)
struct FMetaHumanCharacterFrecklesProperties
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Freckles", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float Density = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Freckles", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float Strength = 0.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Freckles", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float Saturation = 0.6f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Freckles", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float ToneShift = 0.65f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Freckles")
	EMetaHumanCharacterFrecklesMask Mask = EMetaHumanCharacterFrecklesMask::None;
};

USTRUCT(BlueprintType)
struct FMetaHumanCharacterAccentRegionProperties
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accents", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float Redness = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accents", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float Saturation = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accents", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float Lightness = 0.5f;
};

USTRUCT(BlueprintType)
struct FMetaHumanCharacterAccentRegions
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accents")
	FMetaHumanCharacterAccentRegionProperties Scalp;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accents")
	FMetaHumanCharacterAccentRegionProperties Forehead;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accents")
	FMetaHumanCharacterAccentRegionProperties Nose;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accents")
	FMetaHumanCharacterAccentRegionProperties UnderEye;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accents")
	FMetaHumanCharacterAccentRegionProperties Cheeks;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accents")
	FMetaHumanCharacterAccentRegionProperties Lips;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accents")
	FMetaHumanCharacterAccentRegionProperties Chin;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accents")
	FMetaHumanCharacterAccentRegionProperties Ears;
};

UENUM()
enum class EMetaHumanCharacterSkinPreviewMaterial : uint8
{
	Default		UMETA(DisplayName = "Topology"),
	Editable	UMETA(DisplayName = "Skin"),
	Clay		UMETA(DisplayName = "Clay"),
	Gray		UMETA(DisplayName = "Gray"),
	Guides		UMETA(DisplayName = "Guides"),
	Count UMETA(Hidden)
};
ENUM_RANGE_BY_COUNT(EMetaHumanCharacterSkinPreviewMaterial, EMetaHumanCharacterSkinPreviewMaterial::Count);

/**
 * Struct that hard references to all possible textures used in the skin material.
 * This is also used as a utility to pass around skin textures sets
 */
USTRUCT()
struct FMetaHumanCharacterSkinTextureSet
{
	GENERATED_BODY()

	UPROPERTY()
	TMap<EFaceTextureType, TObjectPtr<class UTexture2D>> Face;

	UPROPERTY()
	TMap<EBodyTextureType, TObjectPtr<class UTexture2D>> Body;

	/**
	 * Appends another texture set to this one.
	 * Replaces or adds any new textures from InOther
	 */
	METAHUMANCHARACTER_API void Append(const FMetaHumanCharacterSkinTextureSet& InOther);
};

/**
 * Struct used to hold soft references to a skin texture set. This is
 * used to store override textures in the MetaHuman Character object
 * which are not loaded by default.
 */
USTRUCT(BlueprintType)
struct FMetaHumanCharacterSkinTextureSoftSet
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Textures")
	TMap<EFaceTextureType, TSoftObjectPtr<class UTexture2D>> Face;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Textures")
	TMap<EBodyTextureType, TSoftObjectPtr<class UTexture2D>> Body;

	/**
	 * Load the textures and returns a texture set
	 */
	METAHUMANCHARACTER_API FMetaHumanCharacterSkinTextureSet LoadTextureSet() const;
};

/**
 * Enum with the valid texture resolutions to request from the service
 */
UENUM()
enum class ERequestTextureResolution : int32
{
	Res2k = 2048 UMETA(DisplayName = "2k"),
	Res4k = 4096 UMETA(DisplayName = "4k"),
	Res8k = 8192 UMETA(DisplayName = "8k"),
};
ENUM_RANGE_BY_VALUES(ERequestTextureResolution, ERequestTextureResolution::Res2k, ERequestTextureResolution::Res4k, ERequestTextureResolution::Res8k);

USTRUCT(BlueprintType)
struct FMetaHumanCharacterTextureSourceResolutions
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face")
	ERequestTextureResolution FaceAlbedo = ERequestTextureResolution::Res2k;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face")
	ERequestTextureResolution FaceNormal = ERequestTextureResolution::Res2k;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face")
	ERequestTextureResolution FaceCavity = ERequestTextureResolution::Res2k;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Face")
	ERequestTextureResolution FaceAnimatedMaps = ERequestTextureResolution::Res2k;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	ERequestTextureResolution BodyAlbedo = ERequestTextureResolution::Res2k;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	ERequestTextureResolution BodyNormal = ERequestTextureResolution::Res2k;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	ERequestTextureResolution BodyCavity = ERequestTextureResolution::Res2k;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Body")
	ERequestTextureResolution BodyMasks = ERequestTextureResolution::Res2k;

	/**
	 * @brief Sets all resolutions to be the same
	 */
	METAHUMANCHARACTER_API void SetAllResolutionsTo(ERequestTextureResolution InResolution);

	/**
	 * @brief Returns true if all resolutions are the same as InResolution
	 */
	METAHUMANCHARACTER_API bool AreAllResolutionsEqualTo(ERequestTextureResolution InResolution) const;
};

USTRUCT(BlueprintType)
struct FMetaHumanCharacterSkinSettings
{
	GENERATED_BODY()

public:

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Skin", meta = (ShowOnlyInnerProperties))
	FMetaHumanCharacterSkinProperties Skin;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Freckles", meta = (ShowOnlyInnerProperties))
	FMetaHumanCharacterFrecklesProperties Freckles;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accents", meta = (ShowOnlyInnerProperties))
	FMetaHumanCharacterAccentRegions Accents;

	// Desired resolutions to request when Downloading Source Textures
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Texture Sources")
	FMetaHumanCharacterTextureSourceResolutions DesiredTextureSourcesResolutions;

	// Enables the use texture overrides in the skin material
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Texture Overrides")
	bool bEnableTextureOverrides = false;

	// If bEnableTextureOverrides is enabled, use textures in this texture set as textures of the skin material
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Texture Overrides", meta = (EditCondition = "bEnableTextureOverrides"))
	FMetaHumanCharacterSkinTextureSoftSet TextureOverrides;

	/**
	 * Returns a texture set considering the bEnableTextureOverrides flag. If the flag is enabled any texture
	 * in TextureOverrides are going to be present in the returned texture set
	 */
	METAHUMANCHARACTER_API FMetaHumanCharacterSkinTextureSet GetFinalSkinTextureSet(const FMetaHumanCharacterSkinTextureSet& InSkinTextureSet) const;
};