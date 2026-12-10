// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Curves/RichCurve.h"
#include "Engine/BlendableInterface.h"
#include "Engine/EngineTypes.h"

class FFinalPostProcessSettings;
class FMaterialRenderProxy;
class FSceneView;
class FTexture;

/** A post process material, resolved on the game thread from the UMaterialInterface it was referenced by. */
struct FPostProcessMaterialRenderInput
{
	const FMaterialRenderProxy* MaterialProxy = nullptr;

	/** Name of the material interface. Buffer visualization pipes and display names are keyed by it. */
	FName Name;

	/** Name of the first material interface up the parent chain that isn't a dynamic instance. */
	FString DisplayName;

	EBlendableLocation Location = BL_MAX;
	EBlendMode BlendMode = BLEND_Opaque;
	bool bIsPostProcessMaterial = false;

	/** The material is, or is an instance of, the post process settings' preview blendable. */
	bool bIsPreviewBlendable = false;

	bool IsSet() const
	{
		return MaterialProxy != nullptr;
	}
};

/** One entry of the buffer visualization overview, in the same order as the settings' overview materials. */
struct FBufferVisualizationOverviewRenderInput
{
	/** Unset when the settings entry or its base material is null. */
	FPostProcessMaterialRenderInput Material;

	/** Blendable location of the base material, which decides where in the post process chain the entry renders. */
	EBlendableLocation PassLocation = BL_MAX;
};

/** One color grading or look transform LUT, chosen on the game thread from the view's post process settings. */
struct FPostProcessLUTRenderInput
{
	const FTexture* Texture = nullptr;
	float Weight = 0.0f;

	/** Look transform LUTs only. */
	float GridSize = 0.0f;
};

/**
 * The render resources and data behind the UObjects a view's post process settings reference, captured on the game thread so
 * the render thread never reads the UObjects. The UObject pointers stay in FFinalPostProcessSettings for game thread users.
 */
struct FPostProcessRenderInputs
{
	const FTexture* BloomDirtMask = nullptr;
	const FTexture* AutoExposureMeterMask = nullptr;
	const FTexture* LensFlareBokehShape = nullptr;
	const FTexture* DefaultLensFlareBokehShape = nullptr;
	const FTexture* VignetteTexture = nullptr;

	/** One entry per FFinalPostProcessSettings::ContributingCubemaps entry, in the same order. */
	TArray<const FTexture*, TInlineAllocator<2>> AmbientCubemaps;

	/** An ambient cubemap uses mip filtering other than angular. */
	bool bAmbientCubemapMipGenSettingsWarning = false;

	/** Color grading LUTs to blend. Entry 0 is the neutral LUT, which has no texture. */
	TArray<FPostProcessLUTRenderInput, TInlineAllocator<5>> ColorGradingLUTs;

	TArray<FPostProcessLUTRenderInput, TInlineAllocator<4>> LookTransformLUTs;
	float LookTransformNeutralWeight = 1.0f;

	TOptional<FRichCurve> AutoExposureBiasCurve;
	TOptional<FRichCurve> LocalExposureHighlightContrastCurve;
	TOptional<FRichCurve> LocalExposureShadowContrastCurve;

	/** Post process materials of the blendable manager, stably sorted by location and priority. */
	TArray<FPostProcessMaterialRenderInput, TInlineAllocator<4>> Materials;

	TArray<FBufferVisualizationOverviewRenderInput> BufferVisualizationOverviewMaterials;

	/** Base material of the view's buffer visualization mode, when buffer visualization is shown. */
	FPostProcessMaterialRenderInput BufferVisualizationMaterial;

	FPostProcessMaterialRenderInput VisualizeCalibrationColorMaterial;
	FPostProcessMaterialRenderInput VisualizeCalibrationGrayscaleMaterial;
	FPostProcessMaterialRenderInput VisualizeCalibrationCustomMaterial;
	FPostProcessMaterialRenderInput HighResScreenshotMaterial;
	FPostProcessMaterialRenderInput HighResScreenshotMaskMaterial;
	FPostProcessMaterialRenderInput HighResScreenshotCaptureRegionMaterial;
};

/** Game thread: resolves the UObjects the view's final post process settings reference. */
void CapturePostProcessRenderInputs(const FSceneView& View, FPostProcessRenderInputs& OutInputs);

/** Game thread: chooses the color grading and look transform LUTs to blend. Implemented with the LUT blending pass. */
void CaptureColorGradingLUTs(const FFinalPostProcessSettings& Settings, FPostProcessRenderInputs& OutInputs);
