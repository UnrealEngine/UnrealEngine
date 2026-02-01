// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AccumulationDOFTypes.h"
#include "MoviePipelineDeferredPasses.h"

#include "MoviePipelineAccumulationDOFPass.generated.h"

ACCUMULATIONDOF_API DECLARE_LOG_CATEGORY_EXTERN(LogAccumulationDOFMRQ, Log, All);

class ACineCameraActor;
class FAccumulationDOFSceneViewExtension;
class UApertureSampler;
class UCineCameraComponent;
class UAccumulationDOFComponent;
class UTextureRenderTarget2D;
class UTexture2D;

namespace AccumulationDOF
{
	struct FApertureSamplerConfig;
	struct FApertureSamplerCameraState;
	struct FDeferredPassRenderStatePayload;
}

/**
 * Movie Pipeline render pass for aperture-sampled depth of field.
 *
 * This pass renders multiple aperture samples with off-axis projection matrices and accumulates them 
 * using GPU shaders to produce plausible DOF.
 *
 * Camera parameters (focal length, aperture, focus distance) are read from the CineCameraActor being 
 * rendered by the sequence.
 */
UCLASS(BlueprintType)
class ACCUMULATIONDOF_API UMoviePipelineAccumulationDOFPass : public UMoviePipelineDeferredPassBase
{
	GENERATED_BODY()

public:
	UMoviePipelineAccumulationDOFPass();
	virtual ~UMoviePipelineAccumulationDOFPass();

	/**
	 * Override the number of aperture samples from the AccumulationDOFComponent.
	 * When disabled, uses NumSamples from the AccumulationDOFComponent attached to the camera.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accumulation DOF", meta = (InlineEditConditionToggle))
	bool bOverrideNumApertureSamples = false;

	/**
	 * Number of aperture samples.
	 * Used when bOverrideNumApertureSamples is enabled.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accumulation DOF", meta = (ClampMin = "1", ClampMax = "65536", UIMin = "1", UIMax = "4096", EditCondition = "bOverrideNumApertureSamples"))
	int32 NumApertureSamples = 512;

	/**
	 * Override the DOF splat size from the AccumulationDOFComponent.
	 * When disabled, uses DOFSplatSize from the AccumulationDOFComponent attached to the camera.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accumulation DOF", meta = (InlineEditConditionToggle))
	bool bOverrideDOFSplatSize = false;

	/**
	 * Fraction of main aperture diameter for DOF splat size (0 = disabled).
	 * DOF splats add small engine DOF blur to fill gaps between aperture samples.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accumulation DOF",
		meta = (DisplayName = "DOF Splat Size", ClampMin = "0.0", ClampMax = "1.0", UIMin = "0.0", UIMax = "1.0", EditCondition = "bOverrideDOFSplatSize"))
	float DOFSplatSize = 0.125f;

	/** Force color grading LUT size to 64 during rendering to reduce banding. Not exposed - always enabled. */
	bool bForceColorGradingLUTSize64 = true;

	/** Override the temporal history mode. Not exposed - LastSampleOnly works best. */
	bool bOverrideTemporalHistoryMode = false;

	/** Controls when temporal history (TAA, Lumen) updates during aperture sampling. Not exposed - LastSampleOnly works best. */
	ETemporalHistoryMode TemporalHistoryMode = ETemporalHistoryMode::LastSampleOnly;

	/**
	 * Enable motion blur on the accumulated DOF result.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accumulation DOF", meta = (DisplayName = "Motion Blur"))
	bool bMotionBlur = false;

	/**
	 * Distribute aperture samples across MRQ temporal samples.
	 * Motion blur is achieved through temporal accumulation rather than post-process.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accumulation DOF",
		meta = (DisplayName = "Spatiotemporal Sampling"))
	bool bSpatiotemporalSampling = false;

	/**
	 * Save debug EXR files (individual samples and final accumulation).
	 * Files are saved to the project's Saved/AccumulationDOF_MRQ_Debug folder.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Accumulation DOF|Debug")
	bool bSaveDebugEXR = false;

protected:

	//~ UMoviePipelineRenderPass Interface
	virtual void SetupImpl(const MoviePipeline::FMoviePipelineRenderPassInitSettings& InPassInitSettings) override;
	virtual void TeardownImpl() override;
	virtual void RenderSample_GameThreadImpl(const FMoviePipelineRenderPassMetrics& InSampleState) override;
	virtual void GatherOutputPassesImpl(TArray<FMoviePipelinePassIdentifier>& ExpectedRenderPasses) override;
	virtual void ValidateStateImpl() override;

#if WITH_EDITOR
	virtual FText GetDisplayText() const override;
	virtual FText GetFooterText(UMoviePipelineExecutorJob* InJob) const override;
#endif

	virtual bool IsAntiAliasingSupported() const override
	{
		return false;
	}

	//~ UMoviePipelineImagePassBase Interface
	virtual TSharedPtr<FSceneViewFamilyContext> CalculateViewFamily(FMoviePipelineRenderPassMetrics& InOutSampleState, IViewCalcPayload* OptPayload = nullptr) override;
	virtual void GetViewShowFlags(FEngineShowFlags& OutShowFlag, EViewModeIndex& OutViewModeIndex) const override;
	virtual UE::MoviePipeline::FImagePassCameraViewData GetCameraInfo(FMoviePipelineRenderPassMetrics& InOutSampleState, IViewCalcPayload* OptPayload = nullptr) const override;
	virtual void AddViewExtensions(FSceneViewFamilyContext& InContext, FMoviePipelineRenderPassMetrics& InOutSampleState) override;
	virtual bool IsAutoExposureAllowed(const FMoviePipelineRenderPassMetrics& InSampleState) const override;
	virtual void BlendPostProcessSettings(FSceneView* InView, FMoviePipelineRenderPassMetrics& InOutSampleState, IViewCalcPayload* OptPayload = nullptr) override;
	virtual FSceneViewStateInterface* GetSceneViewStateInterface(IViewCalcPayload* OptPayload = nullptr) override;

private:

	/** Aperture sampler that handles sample rendering and accumulation */
	UPROPERTY(Transient)
	TObjectPtr<UApertureSampler> ApertureSampler;

	/** Current sample being rendered */
	mutable int32 CurrentApertureSampleIndex = -1;

	/** Cached reference to CineCameraComponent for SVE settings. */
	UPROPERTY(Transient)
	TWeakObjectPtr<UCineCameraComponent> CachedCineCameraComponent;

	/** Cached reference to AccumulationDOFComponent (found in CineCameraActor). */
	UPROPERTY(Transient)
	TWeakObjectPtr<UAccumulationDOFComponent> CachedDOFComponent;

	/** Scene View Extension for capture passes (one per aperture sample). */
	TSharedPtr<FAccumulationDOFSceneViewExtension, ESPMode::ThreadSafe> CaptureExtension;

	/** Scene View Extension for injection pass. */
	TSharedPtr<FAccumulationDOFSceneViewExtension, ESPMode::ThreadSafe> InjectionExtension;

	/** Flag to indicate we're doing a capture pass (so AddViewExtensions knows to add the capture SVE). */
	bool bInCapturePass = false;

	/** Flag to indicate we're doing the injection pass (so AddViewExtensions knows to add the injection SVE). */
	bool bInInjectionPass = false;

	/** Track whether we've initialized camera-dependent state. */
	bool bCameraParamsInitialized = false;

	/** Cached SceneFringeIntensity from the first sample's SVE (blended with PP volumes). */
	float CachedSceneFringeIntensity = 0.0f;

	/**  Separate view state for injection renders */
	FSceneViewStateReference InjectionViewState;

	/** Cached motion blur fraction from current frame's sample state. */
	mutable float CachedMotionBlurFraction = 0.0f;

	/** Whether this is the first injection render */
	bool bFirstInjection = true;

	/** Track current output frame for spatiotemporal mode reset detection */
	int32 LastOutputFrameNumber = -1;

	/** Saved LUT size before override (0 if not overridden) */
	int32 SavedLUTSize = 0;

private:

	/** Build sampler config from MRQ settings and component. */
	AccumulationDOF::FApertureSamplerConfig BuildSamplerConfig() const;

	/** Build camera state from current sequence camera. */
	AccumulationDOF::FApertureSamplerCameraState BuildCameraState() const;

	/** Initialize the aperture sampler. */
	void InitializeSampler();

	/** Update camera-dependent state (called each frame). */
	void UpdateCameraDependentState();

	/** Find CineCameraComponent from MRQ's camera binding. */
	UCineCameraComponent* FindCineCameraComponent();

	/** Find AccumulationDOFComponent on the camera actor. */
	UAccumulationDOFComponent* FindAccumulationDOFComponent();

	/** Get effective number of aperture samples (incl. override). */
	int32 GetEffectiveNumApertureSamples() const;

	/** Get effective DOF splat size (incl. override). */
	float GetEffectiveDOFSplatSize() const;

	/** Save debug EXR files. */
	void SaveDebugEXR(int32 FrameNumber);

	/** Render aperture samples distributed among temporal samples */
	void RenderSamples_Spatiotemporal(const FMoviePipelineRenderPassMetrics& InSampleState);

	/** Render all aperture samples in one temporal sample */
	void RenderSamples(const FMoviePipelineRenderPassMetrics& InSampleState);

	/** Render a single aperture sample */
	void RenderSingleApertureSample(
		int32 SampleIndex,
		const FMoviePipelineRenderPassMetrics& InSampleState,
		AccumulationDOF::FDeferredPassRenderStatePayload& Payload);

	/** Injection pass and submit to MRQ */
	void RenderInjectionAndSubmit(
		const FMoviePipelineRenderPassMetrics& InSampleState,
		const FMoviePipelinePassIdentifier& PassIdentifierForCurrentCamera);
};
