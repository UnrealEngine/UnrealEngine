// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "UObject/ObjectMacros.h"

#include "MaterialDefinitions.generated.h"

/**
 * The blending mode for materials
 * @warning This is mirrored in Lightmass, be sure to update the blend mode structure and logic there if this changes.
 * @warning Check UMaterialInstance::Serialize if changed!!
 */
UENUM(BlueprintType)
enum EBlendMode : int
{
	BLEND_Opaque UMETA(DisplayName="Opaque"),
	BLEND_Masked UMETA(DisplayName="Masked"),
	BLEND_Translucent UMETA(DisplayName="Translucent"),
	BLEND_Additive UMETA(DisplayName="Additive"),
	BLEND_Modulate UMETA(DisplayName="Modulate"),
	BLEND_AlphaComposite UMETA(DisplayName = "AlphaComposite (Premultiplied Alpha)"),
	BLEND_AlphaHoldout UMETA(DisplayName = "AlphaHoldout"),
	BLEND_TranslucentColoredTransmittance UMETA(DisplayName = "SUBSTRATE_ONLY - Translucent - Colored Transmittance"), /*Substrate only */
	BLEND_MAX UMETA(Hidden),
	// Renamed blend modes. These blend modes are remapped onto legacy ones and kept hidden for not confusing users in legacy mode, while allowing to use the new blend mode names into code.
	BLEND_TranslucentGreyTransmittance = BLEND_Translucent UMETA(Hidden, DisplayName = "Translucent - Grey Transmittance"), /*Substrate only */
	BLEND_ColoredTransmittanceOnly = BLEND_Modulate UMETA(Hidden, DisplayName = "Colored Transmittance Only"), /*Substrate only */
};

/** The default float precision for material's pixel shaders on mobile devices*/
UENUM()
enum EMaterialFloatPrecisionMode : int
{
	/** Uses project based precision mode setting */
	MFPM_Default UMETA(DisplayName = "Default"),
	/** Force full-precision for MaterialFloat only, no effect on shader codes in .ush/.usf*/
	MFPM_Full_MaterialExpressionOnly UMETA(DisplayName = "Use Full-precision for MaterialExpressions only"),
	/** All the floats are full-precision */
	MFPM_Full UMETA(DisplayName = "Use Full-precision for every float"),
	/** Half precision, except explicit 'float' in .ush/.usf*/
	MFPM_Half UMETA(DisplayName = "Use Half-precision"),
	/* Same as 'Half precision' but includes custom shader parameters uniforms */
	MFPM_Half_WithShaderParameters UMETA(DisplayName = "Use Half-precision including shader parameters"),
	MFPM_MAX,
};

/** Where a translucent material's order independent transparency (AVBOIT) blend weights come from. */
UENUM()
enum class EMaterialOITWeights : uint8
{
	/** Weights from the froxel transmittance volume (AVBOIT): the best ordering, at the cost of an extinction splat of the material. */
	Froxel UMETA(DisplayName = "Froxel Transmittance"),

	/**
	 * Weights from a depth heuristic (weighted blended OIT): no froxel splat, layers are blended by distance rather than ordered.
	 * For content the froxels order poorly, such as many nearly coincident high-opacity layers. Does not occlude froxel weighted
	 * content and is not occluded by it: the two are blended by their relative weights.
	 */
	Depth UMETA(DisplayName = "Depth (Weighted Blended)"),

	/**
	 * No order independent transparency: conventional sorted blending in a separate pass, composited behind the OIT layer of the
	 * same translucency pass, and not occluding it. Nanite meshes have no draw order between clusters, so they blend unsorted, and
	 * Nanite and non-Nanite draws are not sorted together.
	 */
	None UMETA(DisplayName = "None (Sorted)"),
};

/** Describes how to handle lighting of translucent objets */
UENUM()
enum ETranslucencyLightingMode : int
{
	/**
	 * Lighting will be calculated for a volume, without directionality.  Use this on particle effects like smoke and dust.
	 * This is the cheapest per-pixel lighting method, however the material normal is not taken into account.
	 */
	TLM_VolumetricNonDirectional UMETA(DisplayName="Volumetric NonDirectional"),

	 /**
	 * Lighting will be calculated for a volume, with directionality so that the normal of the material is taken into account.
	 * Note that the default particle tangent space is facing the camera, so enable bGenerateSphericalParticleNormals to get a more useful tangent space.
	 */
	TLM_VolumetricDirectional UMETA(DisplayName="Volumetric Directional"),

	/**
	 * Same as Volumetric Non Directional, but lighting is only evaluated at vertices so the pixel shader cost is significantly less.
	 * Note that lighting still comes from a volume texture, so it is limited in range.  Directional lights become unshadowed in the distance.
	 */
	TLM_VolumetricPerVertexNonDirectional UMETA(DisplayName="Volumetric PerVertex NonDirectional"),

	 /**
	 * Same as Volumetric Directional, but lighting is only evaluated at vertices so the pixel shader cost is significantly less.
	 * Note that lighting still comes from a volume texture, so it is limited in range.  Directional lights become unshadowed in the distance.
	 */
	TLM_VolumetricPerVertexDirectional UMETA(DisplayName="Volumetric PerVertex Directional"),

	/**
	 * Lighting will be calculated for a surface. The light is accumulated in a volume so the result is blurry,
	 * limited distance but the per pixel cost is very low. Use this on translucent surfaces like glass and water.
	 * Only diffuse lighting is supported.
	 */
	TLM_Surface UMETA(DisplayName="Surface TranslucencyVolume"),

	/**
	 * Lighting will be calculated for a surface. Use this on translucent surfaces like glass and water.
	 * This is implemented with forward shading so specular highlights from local lights are supported, however many deferred-only features are not.
	 * This is the most expensive translucency lighting method as each light's contribution is computed per-pixel.
	 */
	TLM_SurfacePerPixelLighting UMETA(DisplayName="Surface ForwardShading"),

	TLM_MAX,
};

/** Determines how the refraction offset should be computed for the material. */
UENUM()
enum ERefractionMode : int
{
	/**
	 * Refraction is computed based on the camera vector entering a medium whose index of refraction is defined by the Refraction material input.
	 * The new medium's surface is defined by the material's normal.  With this mode, a flat plane seen from the side will have a constant refraction offset.
	 * This is a physical model of refraction but causes reading outside the scene color texture so is a poor fit for large refractive surfaces like water.
	 */
	RM_IndexOfRefraction UMETA(DisplayName="Index Of Refraction"),

	/**
	 * By default, when the root node refraction pin is unplugged, no refraction will appear.
	 * The refraction offset into Scene Color is computed based on the difference between the per-pixel normal and the per-vertex normal.
	 * With this mode, a material whose normal is the default (0, 0, 1) will never cause any refraction.  This mode is only valid with tangent space normals.
	 * The refraction material input scales the offset, although a value of 1.0 maps to no refraction, and a value of 2 maps to a scale of 1.0 on the offset.
	 * This is a non-physical model of refraction but is useful on large refractive surfaces like water, since offsets have to stay small to avoid reading outside scene color.
	 */
	RM_PixelNormalOffset UMETA(DisplayName="Pixel Normal Offset"),

	/**
	 * By default, when the root node refraction pin is unplugged, no refraction will appear.
	 * Explicit 2D screen offset. This offset is independent of screen resolution and aspect ratio. The user is in charge of any strength and fading.
	 */
	RM_2DOffset UMETA(DisplayName = "2D Offset"),

	/**
	 * Refraction is disabled.
	 */
	RM_None UMETA(DisplayName = "None"),

	/**
	 * Refraction is computed based on the camera vector entering a medium whose index of refraction is defined by the material IOR evaluated from F0.
	 * The new medium's surface is defined by the material's normal.  With this mode, a flat plane seen from the side will have a constant refraction offset.
	 * This is a physical model of refraction but causes reading outside the scene color texture so is a poor fit for large refractive surfaces like water.
	 */
	RM_IndexOfRefractionFromF0 UMETA(DisplayName = "Index Of Refraction From F0"),
};

/** Determines how the refraction account for the coverage with Substrate. It can only be used when Substrate is enabled. */
UENUM()
enum ERefractionCoverageMode : int
{
	/**
	 * This is the pre-Substrate behavior: coverage is ignored and always 1.
	 * When rough refraction is disabled, this is behavior is forced ON.
	 */
	RCM_CoverageIgnored UMETA(DisplayName = "Coverage Ignored"),

	/**
	 * This is a new behavior available with Substrate when rough refraction are enabled: account for roughness, coverage and depth.
	 * This is a more physically based behavior: the background scene will be visible untouched according to (1-coverage),
	 * while the blurred version will be visible according to coverage.
	 */
	RCM_CoverageAccountedFor UMETA(DisplayName = "Coverage Accounted For"),
};

/** Determines how the pixel depth offset is evaluated and applied. Must match PODM_LEGACY in MaterialTemplace.ush.*/
UENUM()
enum EPixelDepthOffsetMode : int
{
	/**
	 * This is the legacy mode where PDO is applied differently for Depth (along View Forward) and world position (along Camera Vector).
	 */
	PDOM_Legacy UMETA(DisplayName = "Legacy"),

	/**
	 * PDO is applied along the Camera Vector for Depth and World Position altogether.
	 */
	PDOM_AlongCameraVector UMETA(DisplayName = "Along Camera Vector"),
};

/**
 * Specifies the overal rendering/shading model for a material
 * @warning Check UMaterialInstance::Serialize if changed!
 */
UENUM()
enum EMaterialShadingModel : int
{
	MSM_Unlit					UMETA(DisplayName="Unlit"),
	MSM_DefaultLit				UMETA(DisplayName="Default Lit"),
	MSM_Subsurface				UMETA(DisplayName="Subsurface"),
	MSM_PreintegratedSkin		UMETA(DisplayName="Preintegrated Skin"),
	MSM_ClearCoat				UMETA(DisplayName="Clear Coat"),
	MSM_SubsurfaceProfile		UMETA(DisplayName="Subsurface Profile"),
	MSM_TwoSidedFoliage			UMETA(DisplayName="Two Sided Foliage"),
	MSM_Hair					UMETA(DisplayName="Hair"),
	MSM_Cloth					UMETA(DisplayName="Cloth"),
	MSM_Eye						UMETA(DisplayName="Eye"),
	MSM_SingleLayerWater		UMETA(DisplayName="SingleLayerWater"),
	MSM_ThinTranslucent			UMETA(DisplayName="Thin Translucent"),
	MSM_Strata					UMETA(DisplayName="Substrate", Hidden),
	/** Number of unique shading models. */
	MSM_NUM						UMETA(Hidden),
	/** Shading model will be determined by the Material Expression Graph,
		by utilizing the 'Shading Model' MaterialAttribute output pin. */
	MSM_FromMaterialExpression	UMETA(DisplayName="From Material Expression"),
	MSM_MAX
};

static_assert(MSM_NUM <= 16, "Do not exceed 16 shading models without expanding FMaterialShadingModelField to support uint32 instead of uint16!");

/** Wrapper for a bitfield of shading models. A material contains one of these to describe what possible shading models can be used by that material. */
USTRUCT()
struct FMaterialShadingModelField
{
	GENERATED_USTRUCT_BODY()

public:
	FMaterialShadingModelField() {}
	FMaterialShadingModelField(EMaterialShadingModel InShadingModel)		{ AddShadingModel(InShadingModel); }

	void AddShadingModel(EMaterialShadingModel InShadingModel)				{ check(InShadingModel < MSM_NUM); ShadingModelField |= (1 << (uint16)InShadingModel); }
	void RemoveShadingModel(EMaterialShadingModel InShadingModel)			{ ShadingModelField &= ~(1 << (uint16)InShadingModel); }
	void ClearShadingModels()												{ ShadingModelField = 0; }

	// Check if any of the given shading models are present
	bool HasAnyShadingModel(const TArray<EMaterialShadingModel>& InShadingModels) const
	{
		for (EMaterialShadingModel ShadingModel : InShadingModels)
		{
			if (HasShadingModel(ShadingModel))
			{
				return true;
			}
		}
		return false;
	}

	bool HasShadingModel(EMaterialShadingModel InShadingModel) const		{ return (ShadingModelField & (1 << (uint16)InShadingModel)) != 0; }
	bool HasOnlyShadingModel(EMaterialShadingModel InShadingModel) const	{ return ShadingModelField == (1 << (uint16)InShadingModel); }
	bool IsUnlit() const													{ return HasShadingModel(MSM_Unlit); }
	bool IsLit() const														{ return !IsUnlit(); }
	bool IsValid() const													{ return (ShadingModelField > 0) && (ShadingModelField < (1 << MSM_NUM)); }
	uint16 GetShadingModelField() const										{ return ShadingModelField; }
	void SetShadingModelField(uint16 InShadingModelField)					{ ShadingModelField = InShadingModelField; }
	int32 CountShadingModels() const										{ return FMath::CountBits(ShadingModelField); }
	EMaterialShadingModel GetFirstShadingModel() const						{ check(IsValid()); return (EMaterialShadingModel)FMath::CountTrailingZeros(ShadingModelField); }

	bool operator==(const FMaterialShadingModelField& Other) const			{ return ShadingModelField == Other.GetShadingModelField(); }
	bool operator!=(const FMaterialShadingModelField& Other) const			{ return ShadingModelField != Other.GetShadingModelField(); }

private:
	UPROPERTY()
	uint16 ShadingModelField = 0;
};

UENUM()
enum EMaterialStencilCompare : int
{
	MSC_Less			UMETA(DisplayName = "Less Than"),
	MSC_LessEqual		UMETA(DisplayName = "Less Than or Equal"),
	MSC_Greater			UMETA(DisplayName = "Greater Than"),
	MSC_GreaterEqual	UMETA(DisplayName = "Greater Than or Equal"),
	MSC_Equal			UMETA(DisplayName = "Equal"),
	MSC_NotEqual		UMETA(DisplayName = "Not Equal"),
	MSC_Never			UMETA(DisplayName = "Never"),
	MSC_Always			UMETA(DisplayName = "Always"),
	MSC_Count			UMETA(Hidden),
};

UENUM()
enum EMaterialShadingRate : int
{
	MSR_1x1				UMETA(DisplayName = "1x1"),
	MSR_2x1				UMETA(DisplayName = "2x1"),
	MSR_1x2				UMETA(DisplayName = "1x2"),
	MSR_2x2				UMETA(DisplayName = "2x2"),
	MSR_4x2				UMETA(DisplayName = "4x2"),
	MSR_2x4				UMETA(DisplayName = "2x4"),
	MSR_4x4				UMETA(DisplayName = "4x4"),
	MSR_Count			UMETA(Hidden),
};

/** Defines how the material reacts on DBuffer decals, later we can expose more variants between None and Default. */
UENUM()
enum EMaterialDecalResponse : int
{
	/** Do not receive decals (Later we still can read the DBuffer channels to customize the effect, this frees up some interpolators). */
	MDR_None UMETA(DisplayName="None"),

	/** Receive Decals, applies all DBuffer channels. */
	MDR_ColorNormalRoughness UMETA(DisplayName="Color Normal Roughness"),
	/** Receive Decals, applies color DBuffer channels. */
	MDR_Color UMETA(DisplayName="Color"),
	/** Receive Decals, applies color and normal DBuffer channels. */
	MDR_ColorNormal UMETA(DisplayName="Color Normal"),
	/** Receive Decals, applies color, roughness, specular and metallic DBuffer channels. */
	MDR_ColorRoughness UMETA(DisplayName="Color Roughness"),
	/** Receive Decals, applies normal DBuffer channels. */
	MDR_Normal UMETA(DisplayName="Normal"),
	/** Receive Decals, applies normal, roughness, specular and metallic DBuffer channels. */
	MDR_NormalRoughness UMETA(DisplayName="Normal Roughness"),
	/** Receive Decals, applies roughness, specular and metallic DBuffer channels. */
	MDR_Roughness UMETA(DisplayName="Roughness"),
	MDR_MAX
};

USTRUCT(BlueprintType)
struct FDisplacementScaling
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Displacement, meta = (NoSpinbox = true, ClampMin = "0.0", UIMin = "0.0"))
	float Magnitude;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Displacement, meta = (NoSpinbox = true, ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0"))
	float Center;

public:
	FDisplacementScaling()
	: Magnitude(4.0f)
	, Center(0.5f)
	{
	}

	/** Equality operator. */
	bool operator==(const FDisplacementScaling& Other) const
	{
		return
			FMath::Abs(Magnitude - Other.Magnitude) <= UE_SMALL_NUMBER &&
			FMath::Abs(Center - Other.Center) <= UE_SMALL_NUMBER;
	}

	/** Inequality operator. */
	bool operator!=(const FDisplacementScaling& Other) const
	{
		return !(*this == Other);
	}
};

USTRUCT(BlueprintType)
struct FDisplacementFadeRange
{
	GENERATED_USTRUCT_BODY()

	/**
	 * How large the max displacement should be, in on-screen pixels, when beginning to fade out displacement.
	 * NOTE: This should be a LARGER number than End Fade Size.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Displacement, meta = (DisplayName="Start Fade Size (Pixels)", NoSpinbox=true, ClampMin="0.0001", UIMin="0.0001"))
	float StartSizePixels;

	/**
	 * How large the max displacement should be, in on-screen pixels, when fading out should complete, and displacement
	 * should be disabled.
	 * NOTE: This should be a SMALLER number than Start Fade Size.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Displacement, meta = (DisplayName="End Fade Size (Pixels)", NoSpinbox=true, ClampMin="0.0001", UIMin="0.0001"))
	float EndSizePixels;

public:
	static FDisplacementFadeRange Invalid()
	{
		return FDisplacementFadeRange(0.0f, 0.0f);
	}

	FDisplacementFadeRange()
	: StartSizePixels(4.0f)
	, EndSizePixels(1.0f)
	{
	}

	FDisplacementFadeRange(float InStartSizePixels, float InEndSizePixels)
	: StartSizePixels(InStartSizePixels)
	, EndSizePixels(InEndSizePixels)
	{
	}

	/** Equality operator. */
	bool operator==(const FDisplacementFadeRange& Other) const
	{
		return FMath::IsNearlyEqual(StartSizePixels, Other.StartSizePixels) &&
			FMath::IsNearlyEqual(EndSizePixels, Other.EndSizePixels);
	}

	/** Inequality operator. */
	bool operator!=(const FDisplacementFadeRange& Other) const
	{
		return !(*this == Other);
	}

	bool IsValid() const
	{
		return StartSizePixels > 0.0f && EndSizePixels > 0.0f;
	}
};
