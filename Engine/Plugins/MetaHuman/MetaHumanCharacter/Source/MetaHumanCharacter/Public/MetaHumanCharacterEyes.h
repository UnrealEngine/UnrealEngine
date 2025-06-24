// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/EnumRange.h"

#include "MetaHumanCharacterEyes.generated.h"

UENUM()
enum class EMetaHumanCharacterEyesBlendMethod : uint8
{
	Radial = 0,
	Structural = 1
};

UENUM()
enum class EMetaHumanCharacterEyesIrisPattern : uint8
{
	Iris001 = 0,
	Iris002,
	Iris003,
	Iris004,
	Iris005,
	Iris006,
	Iris007,
	Iris008,
	Iris009,

	Count UMETA(Hidden)
};
ENUM_RANGE_BY_COUNT(EMetaHumanCharacterEyesIrisPattern, EMetaHumanCharacterEyesIrisPattern::Count);

USTRUCT()
struct FMetaHumanCharacterEyeIrisProperties
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Iris")
	EMetaHumanCharacterEyesIrisPattern IrisPattern = EMetaHumanCharacterEyesIrisPattern::Iris001;

	UPROPERTY(EditAnywhere, Category = "Iris", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float IrisRotation = 0.0f;	

	UPROPERTY(EditAnywhere, Category = "Iris", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float PrimaryColorU = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Iris", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float PrimaryColorV = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Iris", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float SecondaryColorU = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Iris", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float SecondaryColorV = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Iris", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float ColorBlend = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Iris")
	float ColorBlendSoftness = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Iris")
	EMetaHumanCharacterEyesBlendMethod BlendMethod = EMetaHumanCharacterEyesBlendMethod::Structural;

	UPROPERTY(EditAnywhere, Category = "Iris", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float ShadowDetails = 0.5f;

	UPROPERTY(EditAnywhere, Category = "Iris")
	float LimbalRingSize = 0.725f;

	UPROPERTY(EditAnywhere, Category = "Iris")
	float LimbalRingSoftness = 0.085f;

	UPROPERTY(EditAnywhere, Category = "Iris", meta = (HideAlphaChannel))
	FLinearColor LimbalRingColor = FLinearColor::Black;

	UPROPERTY(EditAnywhere, Category = "Iris")
	float GlobalSaturation = 2.0f;

	UPROPERTY(EditAnywhere, Category = "Iris", meta = (HideAlphaChannel))
	FLinearColor GlobalTint = FLinearColor::White;

	bool operator==(const FMetaHumanCharacterEyeIrisProperties& InOther) const
	{
		return IrisPattern == InOther.IrisPattern &&
			IrisRotation == InOther.IrisRotation &&
			PrimaryColorU == InOther.PrimaryColorU &&
			PrimaryColorV == InOther.PrimaryColorV &&
			SecondaryColorU == InOther.SecondaryColorU &&
			SecondaryColorV == InOther.SecondaryColorV &&
			ColorBlend == InOther.ColorBlend &&
			ColorBlendSoftness == InOther.ColorBlendSoftness &&
			BlendMethod == InOther.BlendMethod &&
			ShadowDetails == InOther.ShadowDetails &&
			LimbalRingColor == InOther.LimbalRingColor &&
			LimbalRingSize == InOther.LimbalRingSize &&
			LimbalRingSoftness == InOther.LimbalRingSoftness &&
			GlobalSaturation == InOther.GlobalSaturation &&
			GlobalTint == InOther.GlobalTint;
	}

	bool operator!=(const FMetaHumanCharacterEyeIrisProperties& InOther) const
	{
		return !(*this == InOther);
	}
};

USTRUCT()
struct FMetaHumanCharacterEyePupilProperties
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Pupil")
	float Dilation = 1.025f;

	UPROPERTY(EditAnywhere, Category = "Pupil")
	float Feather = 0.8f;

	bool operator==(const FMetaHumanCharacterEyePupilProperties& InOther) const
	{
		return Dilation == InOther.Dilation &&
			Feather == InOther.Feather;
	}

	bool operator!=(const FMetaHumanCharacterEyePupilProperties& InOther) const
	{
		return !(*this == InOther);
	}
};

USTRUCT()
struct FMetaHumanCharacterEyeScleraProperties
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Sclera", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float Rotation = 0.0f;

	
	// If enabled allows the use of a custom sclera tint value.
	// If disabled, the Sclera tint will be calculated based on the Skin Tone
	UPROPERTY(EditAnywhere, Category = "Sclera")
	bool bUseCustomTint = false;

	UPROPERTY(EditAnywhere, Category = "Sclera", meta = (HideAlphaChannel, EditCondition = "bUseCustomTint"))
	FLinearColor Tint = FLinearColor::White;

	UPROPERTY(EditAnywhere, Category = "Sclera")
	float TransmissionSpread = 0.115f;

	UPROPERTY(EditAnywhere, Category = "Sclera")
	FLinearColor TransmissionColor = FLinearColor::White;

	UPROPERTY(EditAnywhere, Category = "Sclera")
	float VascularityIntensity = 1.0f;

	UPROPERTY(EditAnywhere, Category = "Sclera")
	float VascularityCoverage = 0.2f;

	bool operator==(const FMetaHumanCharacterEyeScleraProperties& InOther) const
	{
		return Rotation == InOther.Rotation &&
			bUseCustomTint == InOther.bUseCustomTint &&
			(bUseCustomTint? Tint == InOther.Tint : true) &&
			TransmissionSpread == InOther.TransmissionSpread &&
			TransmissionColor == InOther.TransmissionColor &&
			VascularityIntensity == InOther.VascularityIntensity &&
			VascularityCoverage == InOther.VascularityCoverage;
	}

	bool operator!=(const FMetaHumanCharacterEyeScleraProperties& InOther) const
	{
		return !(*this == InOther);
	}

};

USTRUCT()
struct FMetaHumanCharacterEyeCorneaProperties
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Cornea")
	float Size = 0.165f;

	UPROPERTY(EditAnywhere, Category = "Cornea")
	float LimbusSoftness = 0.09f;

	UPROPERTY(EditAnywhere, Category = "Cornea", meta = (HideAlphaChannel))
	FLinearColor LimbusColor = FLinearColor::White;

	bool operator==(const FMetaHumanCharacterEyeCorneaProperties& InOther) const
	{
		return Size == InOther.Size &&
			LimbusSoftness == InOther.LimbusSoftness &&
			LimbusColor == InOther.LimbusColor;
	}

	bool operator!=(const FMetaHumanCharacterEyeCorneaProperties& InOther) const
	{
		return !(*this == InOther);
	}
};

USTRUCT()
struct METAHUMANCHARACTER_API FMetaHumanCharacterEyeProperties
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Iris", meta = (ShowOnlyInnerProperties))
	FMetaHumanCharacterEyeIrisProperties Iris;

	UPROPERTY(EditAnywhere, Category = "Pupil", meta = (ShowOnlyInnerProperties))
	FMetaHumanCharacterEyePupilProperties Pupil;

	UPROPERTY(EditAnywhere, Category = "Cornea", meta = (ShowOnlyInnerProperties))
	FMetaHumanCharacterEyeCorneaProperties Cornea;

	UPROPERTY(EditAnywhere, Category = "Sclera", meta = (ShowOnlyInnerProperties))
	FMetaHumanCharacterEyeScleraProperties Sclera;

	bool operator==(const FMetaHumanCharacterEyeProperties& InOther) const
	{
		return Iris == InOther.Iris &&
			Pupil == InOther.Pupil &&
			Cornea == InOther.Cornea &&
			Sclera == InOther.Sclera;
	}

	bool operator!=(const FMetaHumanCharacterEyeProperties& InOther) const
	{
		return !(*this == InOther);
	}
};

USTRUCT()
struct METAHUMANCHARACTER_API FMetaHumanCharacterEyesSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Eye", meta = (ShowOnlyInnerProperties))
	FMetaHumanCharacterEyeProperties EyeLeft;

	UPROPERTY(EditAnywhere, Category = "Eye", meta = (ShowOnlyInnerProperties))
	FMetaHumanCharacterEyeProperties EyeRight;

	bool operator==(const FMetaHumanCharacterEyesSettings& InOther) const
	{
		return EyeLeft == InOther.EyeLeft &&
			EyeRight == InOther.EyeRight;
	}

	bool operator!=(const FMetaHumanCharacterEyesSettings& InOther) const
	{
		return !(*this == InOther);
	}
};

UENUM()
enum class EMetaHumanCharacterEyelashesType : uint8
{
	None,
	Sparse,
	ShortFine,
	Thin,
	SlightCurl,
	LongCurl,
	ThickCurl,

	Count UMETA(Hidden)
};
ENUM_RANGE_BY_COUNT(EMetaHumanCharacterEyelashesType, EMetaHumanCharacterEyelashesType::Count);

USTRUCT()
struct FMetaHumanCharacterEyelashesProperties
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "Eyelashes")
	EMetaHumanCharacterEyelashesType Type = EMetaHumanCharacterEyelashesType::None;

	UPROPERTY(EditAnywhere, Category = "Eyelashes", meta = (HideAlphaChannel))
	FLinearColor DyeColor = FLinearColor::White;

	UPROPERTY(EditAnywhere, Category = "Eyelashes", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float Melanin = 0.3f;

	UPROPERTY(EditAnywhere, Category = "Eyelashes", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float Redness = 0.28f;

	UPROPERTY(EditAnywhere, Category = "Eyelashes", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float Roughness = 0.25f;

	UPROPERTY(EditAnywhere, Category = "Eyelashes", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float SaltAndPepper = 0.20f;

	UPROPERTY(EditAnywhere, Category = "Eyelashes", meta = (UIMin = "0", UIMax = "1", ClampMin = "0", ClampMax = "1"))
	float Lightness = 0.50f;

	UPROPERTY(EditAnywhere, Category = "Eyelashes")
	bool bEnableGrooms = true;

	bool operator==(const FMetaHumanCharacterEyelashesProperties& InOther) const
	{
		return Type == InOther.Type &&
			DyeColor == InOther.DyeColor &&
			Melanin == InOther.Melanin &&
			Redness == InOther.Redness &&
			Roughness == InOther.Roughness &&
			SaltAndPepper == InOther.SaltAndPepper &&
			Lightness == InOther.Lightness &&
			bEnableGrooms == InOther.bEnableGrooms;
	}

	bool operator!=(const FMetaHumanCharacterEyelashesProperties& InOther) const
	{
		return !(*this == InOther);
	}

	bool AreMaterialsUpdated(const FMetaHumanCharacterEyelashesProperties& InOther) const
	{
		return !(DyeColor == InOther.DyeColor &&
			Melanin == InOther.Melanin &&
			Redness == InOther.Redness &&
			Roughness == InOther.Roughness);
	}
};