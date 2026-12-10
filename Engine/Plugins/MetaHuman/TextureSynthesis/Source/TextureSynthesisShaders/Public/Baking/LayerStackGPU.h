// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Baking/LightingBakeGPU.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/IntPoint.h"
#include "Math/Vector.h"
#include "RenderGraphFwd.h"
#include "RenderGraphResources.h"
#include "ResourceSource.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#define UE_API TEXTURESYNTHESISSHADERS_API

/**
 * A Substance Painter style lighting layer stack on the GPU: the Baked Lighting Stylized filter with Replace, then fill
 * layers with a uniform color, a blend mode, an opacity and a mask built by ordered operations. It reproduces the layer
 * stack of a Painter lighting project as the preset files under Resources/LightingPresets describe it (LayerStackPreset.h).
 * Every blend is a linear-light blend with the sRGB curve, mixed by opacity times mask. Painter does not document these
 * formulas; they were measured on Painter exports with one setting changed at a time (filter, AO generator, blending
 * space, blur, Levels, paint strokes, group isolation) and on renders of the curvature generator graph.
 * Shaders: Shaders/Private/LayerStack.usf and CurvatureGenerator.usf.
 */
namespace UE::TextureSynthesis::Baking
{
/** Blend modes of the ported layers. Layers inside a Normal group render as Normal, which is how the preset files record them. */
enum class EPainterBlend : uint8
{
	Normal,
	Multiply,
	Lighten,
};

enum class EMaskOperation : uint8
{
	/** The Ambient Occlusion generator with blur, texture and micro details off. */
	AOGenerator,
	/** Convolution with a measured kernel, zero outside the texture. */
	Blur,
	/** Painter's Levels with clamp off: gamma is the exponent, the input is not clamped above input max, the output is clipped. */
	Levels,
	/** A Paint effect in Subtract mode: (1 - a) mask + max(a mask - premultiplied, 0). */
	SubtractStrokes,
	/** The mask is a bitmap. */
	Bitmap,
	/**
	 * Painter's curvature generator (the mg_curvature graph) on the curvature mesh map, with contrast, brightness,
	 * texture and micro details off.
	 */
	CurvatureGenerator,
	/**
	 * A Paint effect with Normal blend: (1 - a) mask + premultiplied, with per-texel opacity a and premultiplied = a c.
	 * Black strokes therefore remove mask.
	 */
	NormalStrokes,
};

/** The generator scales in blend order. Sharp is the input itself; the others are filtered. */
enum class ECurvatureScale : uint8
{
	Sharp,
	Fine,
	Soft,
	Medium,
	Large,
	Big,
	Huge,
	Count,
};

/**
 * The measured filters of the curvature generator at one texture size, from Resources/CurvatureGenerator. Each filtered
 * scale is a sum of two separable terms applied with wrap-around: out(x) = sum_j Rows[2 j + t] in(x + half - j) along
 * the width, then the same with Columns along the height, summed over the terms t, plus Background.
 */
struct FCurvatureGeneratorKernels
{
	struct FScale
	{
		/** Taps x 2 terms, interleaved per tap; an odd number of taps. */
		TArray<float> Rows;
		TArray<float> Columns;
		float Background = 0.5f;
	};
	FIntPoint TextureSize = FIntPoint::ZeroValue;
	/** Indexed by ECurvatureScale; Sharp stays empty. */
	FScale Scales[static_cast<int32>(ECurvatureScale::Count)];
};

/**
 * Loads the kernels of another folder of a resource source, for example CurvatureGenerator_FNv2_1024: manifest.json
 * of format ts-curvature-generator-kernels and the row and column files it names. Every call reads the files again;
 * the caller keeps the result.
 */
UE_API TSharedPtr<const FCurvatureGeneratorKernels> LoadCurvatureGeneratorKernels(const IResourceSource& Source, const FString& Directory, FString& OutError);

struct FMaskOperation
{
	EMaskOperation Type = EMaskOperation::Bitmap;
	/** AOGenerator. */
	float AOBalance = 0.5f;
	float AOContrast = 0.0f;
	bool bAOInvert = false;
	float GlobalBalance = 0.5f;
	float GlobalContrast = 0.0f;
	bool bGlobalInvert = false;
	/** Blur: an odd-sized kernel, row-major, center at (height / 2, width / 2), applied as given. */
	FIntPoint KernelSize = FIntPoint::ZeroValue;
	TArray<float> Kernel;
	/** Levels. */
	float InputMin = 0.0f;
	float InputMax = 1.0f;
	float Gamma = 1.0f;
	float OutputMin = 0.0f;
	float OutputMax = 1.0f;
	/** SubtractStrokes and NormalStrokes: one float per texel of the texture, row-major. */
	TArray<float> Alpha;
	TArray<float> Premultiplied;
	/** Bitmap: one float per texel of the texture. */
	TArray<float> Bitmap;
	/** CurvatureGenerator: mode 1 Edges, 2 Cavities or 4 Unprocessed, and the scale weights in ECurvatureScale order. The global fields above apply. */
	int32 CurvatureMode = 2;
	float CurvatureWeights[static_cast<int32>(ECurvatureScale::Count)] = {};
	/** Not measured; Validate rejects values other than 0, 0 and false. */
	float CurvatureContrast = 0.0f;
	float CurvatureBrightness = 0.0f;
	bool bCurvatureInvert = false;
};

struct FPainterLayer
{
	FString Name;
	bool bVisible = true;
	EPainterBlend Blend = EPainterBlend::Normal;
	float Opacity = 1.0f;
	/** sRGB display values, as Painter shows them. */
	FVector3f Color = FVector3f(1.0f);
	/** Bottom to top. */
	TArray<FMaskOperation> Mask;
};

struct FLayerStackSettings
{
	/** The filter knobs, bFilterVisible and FilterOpacity. */
	FLightingBakeSettings Filter;
	/** Bottom to top. */
	TArray<FPainterLayer> Layers;
	/** Needed when a visible layer uses the curvature generator. */
	TSharedPtr<const FCurvatureGeneratorKernels> CurvatureKernels;

	bool Validate(FIntPoint TextureSize, FString& OutError) const;
	UE_API bool UsesCurvature() const;
};

/**
 * GPU copies of the stroke and bitmap images of one preset (FMaskOperation::Alpha, Premultiplied and Bitmap), made by the
 * first graph that reads them and kept while this object lives, so that later bakes do not upload them again. Images
 * with equal bytes share one buffer. The arrays must stay alive and unchanged while this object lives: keep it with the
 * FLayerStackSettings whose images it holds. Render thread only: Get and the graphs' callbacks run there, inside render
 * commands, and the graphs write the kept buffers when they execute, so a lock could not cover them anyway.
 */
class FLayerStackGPUImages
{
public:
	FLayerStackGPUImages() = default;
	FLayerStackGPUImages(const FLayerStackGPUImages&) = delete;
	FLayerStackGPUImages& operator=(const FLayerStackGPUImages&) = delete;
	UE_API ~FLayerStackGPUImages();

	/** The buffer that holds Values: the kept copy, or an upload that the graph keeps when it executes. */
	FRDGBufferRef Get(FRDGBuilder& GraphBuilder, const TArray<float>& Values, const TCHAR* Name);

private:
	struct FEntry
	{
		const TArray<float>* Source = nullptr;
		TRefCountPtr<FRDGPooledBuffer> Pooled;
		/** The graph that uploads the entry and its buffer, until that graph has executed. */
		const FRDGBuilder* PendingGraph = nullptr;
		FRDGBufferRef PendingBuffer = nullptr;
	};
	/** One entry per distinct content; each is allocated once, so that a queued extraction writes to a stable address. */
	TArray<TUniquePtr<FEntry>> Entries;
	TMap<const float*, int32> EntryOfData;
};

/** The options of a mask chain (AddLayerMaskPasses). */
struct FLayerMaskChainOptions
{
	/** When set, the stroke and bitmap images come from it instead of an upload per graph. The result is the same in every bit. */
	FLayerStackGPUImages* Images = nullptr;
	/**
	 * Above 1, each blur, and the Levels operations that directly follow a blur, run at 1 / divisor of the texture size
	 * along each axis: the mask is reduced by the mean of divisor x divisor texels, blurred with the kernel resampled to
	 * the reduced size (ResampleBlurKernel), and enlarged back by bilinear interpolation before the next other operation
	 * and at the end of the chain. This changes the pixels (bake.mask_blur_resolution_divisor, default 1). The texture
	 * size must be a multiple of the divisor.
	 */
	int32 BlurResolutionDivisor = 1;
};
}

#undef UE_API
