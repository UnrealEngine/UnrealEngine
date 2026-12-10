// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/Vector.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/ObjectMacros.h"
#include "EditorSubsystem.h"
#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "Engine/EngineTypes.h"
#include "TickableEditorObject.h"
#include "PixelInspectorSubsystem.generated.h"

#define UE_API PIXELINSPECTORMODULE_API

namespace PixelInspector { class FPixelSampler; }

/** A currently open editor viewport and the information needed to request pixels from it. */
USTRUCT(meta = (PythonType))
struct FPixelInspectorViewport
{
	GENERATED_BODY()

	/** View-state identifier used for sampling; valid while its viewport and world-bound view state remain unchanged. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 ViewportId = INDEX_NONE;

	/** Current viewport dimensions in pixels, including any letterbox area. */
	UPROPERTY(meta = (PythonReadOnly))
	FIntPoint Size = FIntPoint::ZeroValue;

	/** True for a level-editor viewport; false for asset-editor and other preview viewports. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsLevelViewport = false;

	/** Level-editor viewport key accepted by LevelEditorSubsystem functions such as EditorSetViewportRealtime; None for other viewports. */
	UPROPERTY(meta = (PythonReadOnly))
	FName ConfigKey;

	/** Whether the viewport is configured to render continuously. Hidden viewports may still stop rendering. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsRealtime = false;
};

/** Substrate material properties of the first shading component. */
USTRUCT(BlueprintType, meta = (PythonType))
struct FPixelInspectorSubstrateSample
{
	GENERATED_BODY()

	/** Whether Substrate data is available. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Substrate)
	bool bIsValid = false;

	/** Number of stored shading components. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Substrate)
	int32 ClosureCount = 0;

	/** World-space normal. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Substrate)
	FVector Normal = FVector::ZeroVector;

	/** Diffuse color. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Substrate)
	FLinearColor DiffuseColor = FLinearColor::Black;

	/** Specular color at normal incidence (F0). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Substrate)
	FLinearColor SpecularColor = FLinearColor::Black;

	/** Roughness, 0 (smooth) to 1 (rough). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Substrate)
	float Roughness = 0.f;

	/** Material AO, 0 (occluded) to 1 (unoccluded). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Substrate)
	float AmbientOcclusion = 0.f;
};

/** A completed pixel sample with color and material properties. */
USTRUCT(meta = (PythonType))
struct FPixelInspectorSample
{
	GENERATED_BODY()

	/** Substrate material properties. */
	UPROPERTY(meta = (PythonReadOnly))
	FPixelInspectorSubstrateSample Substrate;

	/** View-state identifier used for sampling; valid while its viewport and world-bound view state remain unchanged. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 ViewportId = INDEX_NONE;

	/** Zero-based viewport pixel, including any letterbox offset. */
	UPROPERTY(meta = (PythonReadOnly))
	FIntPoint Coordinate = FIntPoint::ZeroValue;

	/** Viewport dimensions in pixels when this sample was requested. */
	UPROPERTY(meta = (PythonReadOnly))
	FIntPoint ViewportSize = FIntPoint::ZeroValue;

	/** Rendered bounds in viewport pixels, excluding letterboxing; used to map context cells back to viewport coordinates. */
	UPROPERTY(meta = (PythonReadOnly))
	FIntRect ViewRect = FIntRect(0, 0, 0, 0);

	/** Rendered view-family frame number. All samples in a batch have the same number. */
	UPROPERTY(meta = (PythonReadOnly))
	int64 FrameNumber = 0;

	/** True when all three color stages were read successfully. False for letterbox pixels; check material validity separately. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bIsValid = false;

	/** True when supported legacy GBuffer A, B and C were decoded.
	 * False for material overrides (including Lighting Only, Detail Lighting and Reflections), unlit/path-traced views,
	 * Substrate adaptive material buffers or unavailable legacy buffers. Color validity is independent.
	 * AO overrides and debug color/roughness adjustments may still affect the sampled values.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bGBufferValid = false;

	/** True when GBuffer D was read and this shading model has a supported custom-data decoder. False for Eye. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bCustomDataValid = false;

	/** Row-major 7x7 colors in the final post-process texture: (-3,-3) to (+3,+3), center at index 24.
	 * Neighbors are texture pixels; with resolution scaling they can differ from viewport pixels.
	 * Colors are linearized with the same units as FinalColor.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FLinearColor> FinalColorContext;

	/** False for cells outside the rendered view; all cells are false for a letterbox sample. Ignore invalid colors. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<bool> FinalColorContextValid;

	/** Size of the sampled final-color view; identifies any resolution scaling. */
	UPROPERTY(meta = (PythonReadOnly))
	FIntPoint FinalColorViewSize = FIntPoint::ZeroValue;

	/** Tonemapped color after AA and after-tonemap materials, before selection outlines, editor/debug overlays,
	 * visualizations, HMD distortion, the screenshot mask and viewport upscaling.
	 * Linearized final color. PQ/scRGB: Rec.709, 1.0 = 100 nits. SDR preserves the existing inverse transfer/gamma decoding.
	 */
	UPROPERTY(meta = (PythonReadOnly))
	FLinearColor FinalColor = FLinearColor::Black;

	/** Exposure multiplier used for this rendered frame. */
	UPROPERTY(meta = (PythonReadOnly))
	float PreExposure = 1.f;

	/** Scene-linear working-space color, with pre-exposure removed. */
	UPROPERTY(meta = (PythonReadOnly))
	FLinearColor SceneColorBeforePostProcessing = FLinearColor::Black;

	/** Scene-linear working-space color immediately before tonemapping, with pre-exposure removed. */
	UPROPERTY(meta = (PythonReadOnly))
	FLinearColor SceneColorBeforeTonemap = FLinearColor::Black;

	/** Luminance of SceneColorBeforeTonemap, computed using the engine working color space. */
	UPROPERTY(meta = (PythonReadOnly))
	float LuminanceBeforeTonemap = 0.f;

	/** Decoded world-space surface normal from GBuffer A; requires bGBufferValid. */
	UPROPERTY(meta = (PythonReadOnly))
	FVector Normal = FVector::ZeroVector;

	/** Raw normalized per-object data from GBuffer A alpha; requires bGBufferValid. */
	UPROPERTY(meta = (PythonReadOnly))
	float PerObjectGBufferData = 0.f;

	/** Material metallic value from GBuffer B, normally in [0,1]; requires bGBufferValid. */
	UPROPERTY(meta = (PythonReadOnly))
	float Metallic = 0.f;

	/** Material specular value from GBuffer B, normally in [0,1]; requires bGBufferValid. */
	UPROPERTY(meta = (PythonReadOnly))
	float Specular = 0.f;

	/** Material roughness from GBuffer B, normally in [0,1]; requires bGBufferValid. */
	UPROPERTY(meta = (PythonReadOnly))
	float Roughness = 0.f;

	/** Legacy shading model decoded from GBuffer B; requires bGBufferValid. */
	UPROPERTY(meta = (PythonReadOnly))
	TEnumAsByte<EMaterialShadingModel> MaterialShadingModel = MSM_Unlit;

	/** Packed selective-output flag bits from GBuffer B, with shading-model bits removed; requires bGBufferValid. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 SelectiveOutputMask = 0;

	/** Decoded linear material base color from GBuffer C; requires bGBufferValid. */
	UPROPERTY(meta = (PythonReadOnly))
	FLinearColor BaseColor = FLinearColor::Black;

	/** Decoded indirect irradiance when static lighting is allowed, otherwise 1; requires bGBufferValid. */
	UPROPERTY(meta = (PythonReadOnly))
	float IndirectIrradiance = 0.f;

	/** Material ambient occlusion when static lighting is disabled, otherwise 1; requires bGBufferValid. */
	UPROPERTY(meta = (PythonReadOnly))
	float AmbientOcclusion = 0.f;

	/** Linear subsurface color for Subsurface, Preintegrated Skin, Two Sided Foliage or Cloth; requires bCustomDataValid. */
	UPROPERTY(meta = (PythonReadOnly))
	FLinearColor SubSurfaceColor = FLinearColor::Black;

	/** Encoded RGB profile data for Subsurface Profile, not a resolved profile asset; requires bCustomDataValid. */
	UPROPERTY(meta = (PythonReadOnly))
	FVector SubsurfaceProfile = FVector::ZeroVector;

	/** Custom-data opacity for Subsurface, Preintegrated Skin or Two Sided Foliage; requires bCustomDataValid. */
	UPROPERTY(meta = (PythonReadOnly))
	float Opacity = 0.f;

	/** Clear Coat layer weight; requires bCustomDataValid and the Clear Coat shading model. */
	UPROPERTY(meta = (PythonReadOnly))
	float ClearCoat = 0.f;

	/** Clear Coat layer roughness; requires bCustomDataValid and the Clear Coat shading model. */
	UPROPERTY(meta = (PythonReadOnly))
	float ClearCoatRoughness = 0.f;

	/** World-space direction decoded from Hair custom data; requires bCustomDataValid and the Hair shading model. */
	UPROPERTY(meta = (PythonReadOnly))
	FVector WorldNormal = FVector::ZeroVector;

	/** Hair back-lighting value; requires bCustomDataValid and the Hair shading model. */
	UPROPERTY(meta = (PythonReadOnly))
	float BackLit = 0.f;

	/** Cloth blend weight; requires bCustomDataValid and the Cloth shading model. */
	UPROPERTY(meta = (PythonReadOnly))
	float Cloth = 0.f;

	/** Reserved Eye tangent. Eye custom-data decoding is unsupported and this field remains zero. */
	UPROPERTY(meta = (PythonReadOnly))
	FVector EyeTangent = FVector::ZeroVector;

	/** Reserved Eye iris mask. Eye custom-data decoding is unsupported and this field remains zero. */
	UPROPERTY(meta = (PythonReadOnly))
	float IrisMask = 0.f;

	/** Reserved Eye iris distance. Eye custom-data decoding is unsupported and this field remains zero. */
	UPROPERTY(meta = (PythonReadOnly))
	float IrisDistance = 0.f;
};

/** Awaitable result of a single-pixel request; errors and cancellation use the async-result base class. */
UCLASS(MinimalAPI)
class UAsyncFunctionResultPixelInspector : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	/** Completed pixel snapshot. Meaningful only after successful completion with no Error. */
	UPROPERTY(meta = (PythonReadOnly))
	FPixelInspectorSample Value;

	/** Complete with a pixel snapshot and notify listeners; returns false if completion was already claimed. */
	bool SetValue(FPixelInspectorSample InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	}
};

/** Awaitable result of a same-frame pixel batch, preserving the requested coordinate order. */
UCLASS(MinimalAPI)
class UAsyncFunctionResultPixelInspectorBatch : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	/** Completed snapshots in requested order, including duplicates. Meaningful only after successful completion with no Error. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FPixelInspectorSample> Value;

	/** Complete with ordered snapshots and notify listeners; returns false if completion was already claimed. */
	bool SetValue(TArray<FPixelInspectorSample> InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	}
};

/** Samples rendered editor viewports using the same decoding as the Pixel Inspector UI. */
UCLASS(MinimalAPI)
class UPixelInspectorSubsystem : public UEditorSubsystem, public FTickableEditorObject
{
	GENERATED_BODY()

public:
	//~ Begin UEditorSubsystem Interface
	virtual void Deinitialize() override;
	//~ End UEditorSubsystem Interface

	//~ Begin FTickableEditorObject Interface
	virtual void Tick(float DeltaTime) override;
	virtual ETickableTickType GetTickableTickType() const override;
	virtual bool IsTickable() const override;
	virtual TStatId GetStatId() const override;
	//~ End FTickableEditorObject Interface

	/** IDs are valid while the corresponding viewport and world-bound view state remain unchanged. */
	UFUNCTION(meta = (PythonCallable), Category = "Pixel Inspector")
	UE_API TArray<FPixelInspectorViewport> GetViewports() const;

	/** Await a pixel from the next rendered frame. One pending request slot is shared by all script callers in the editor,
	 * across SamplePixel and SamplePixels; it is independent of the Pixel Inspector panel.
	 * Requires deferred rendering with full post-processing; minimal post-processing and DOF visualization are rejected.
	 * Times out after 10 seconds. Letterbox pixels return an invalid sample with every context cell invalid.
	 * Running viewports are never explicitly drawn. For a paused viewport, opt in to one draw with RenderIfNeeded.
	 */
	UFUNCTION(meta = (PythonCallable, CPP_Default_bRenderIfNeeded = "false"), Category = "Pixel Inspector")
	UE_API UAsyncFunctionResultPixelInspector* SamplePixel(int32 ViewportId, FIntPoint Coordinate, bool bRenderIfNeeded = false);

	/** Sample 1-256 pixels from one frame using asynchronous GPU readback. Order and duplicates are preserved.
	 * Coordinates outside the viewport are rejected. Letterbox pixels return invalid samples without failing the batch.
	 * GPU copies contain only requested pixels and their context, with staging bounded by the 256-sample limit.
	 * One pending request slot is shared by all script callers in the editor, across SamplePixel and SamplePixels.
	 * Requires deferred rendering with full post-processing; minimal post-processing and DOF visualization are rejected.
	 * Running viewports are never explicitly drawn; paused viewports require RenderIfNeeded. Times out after 10 seconds.
	 * Eye custom data is unsupported. Substrate values cover the first shading component only.
	 */
	UFUNCTION(meta = (PythonCallable, CPP_Default_bRenderIfNeeded = "false"), Category = "Pixel Inspector")
	UE_API UAsyncFunctionResultPixelInspectorBatch* SamplePixels(int32 ViewportId, const TArray<FIntPoint>& Coordinates, bool bRenderIfNeeded = false);

	/** Whether any script caller's single-pixel request or batch is awaiting completion; canceled readbacks may still be draining. */
	UFUNCTION(meta = (PythonCallable), Category = "Pixel Inspector")
	UE_API bool IsSampling() const;

	/** Stop the shared pending script request, regardless of its caller. Completed snapshots remain valid. */
	UFUNCTION(meta = (PythonCallable), Category = "Pixel Inspector")
	UE_API void CancelSampling();

private:
	/** Raises a script error and returns false on rejection. A result its owner already settled is returned in
	 *  OutReleased so the caller can notify its listeners once the new request owns the sampler. */
	bool StartBatch(int32 ViewportId, const TArray<FIntPoint>& Coordinates, bool bRenderIfNeeded, TObjectPtr<UAsyncFunctionResult>& OutReleased);

	/** Clears pending ownership before notifying listeners. An empty error publishes the completed snapshots. */
	void FinishBatch(const FString& Error, TArray<FPixelInspectorSample> Samples = {});

	/** Completes a result and notifies its listeners; null and already complete results are ignored. */
	static void SettleResult(UAsyncFunctionResult* Result, const FString& Error, TArray<FPixelInspectorSample> Samples);

	/** Independent of the UI panel's sampler, so neither consumer can cancel the other. */
	TSharedPtr<PixelInspector::FPixelSampler> Sampler;

	/** Rejects requests started by cancellation listeners during Deinitialize. */
	bool bDeinitializing = false;

	/** Keeps the outstanding async result alive until it completes or is canceled. */
	UPROPERTY(Transient)
	TObjectPtr<UAsyncFunctionResult> PendingResult;
};

#undef UE_API
