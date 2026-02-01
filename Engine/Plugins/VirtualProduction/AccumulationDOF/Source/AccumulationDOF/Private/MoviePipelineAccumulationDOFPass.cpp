// Copyright Epic Games, Inc. All Rights Reserved.

#include "MoviePipelineAccumulationDOFPass.h"

#include "AccumulationDOFComponent.h"
#include "AccumulationDOFMath.h"
#include "AccumulationDOFSceneViewExtension.h"
#include "AccumulationDOFShaders.h"
#include "AccumulationDOFUtils.h"
#include "ApertureSampler.h"

#include "Camera/PlayerCameraManager.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Engine/TextureRenderTarget.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineModule.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "ImagePixelData.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Misc/Paths.h"
#include "MoviePipeline.h"
#include "MoviePipelineCameraSetting.h"
#include "MoviePipelineHighResSetting.h"
#include "MoviePipelineOutputBase.h"
#include "MoviePipelineOutputBuilder.h"
#include "MoviePipelinePrimaryConfig.h"
#include "MovieRenderOverlappedImage.h"
#include "MovieRenderPipelineDataTypes.h"
#include "RenderingThread.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "TextureResource.h"


DEFINE_LOG_CATEGORY(LogAccumulationDOFMRQ);


namespace AccumulationDOF
{

struct FDeferredPassRenderStatePayload : public UMoviePipelineImagePassBase::IViewCalcPayload
{
	int32 CameraIndex;
	FIntPoint TileIndex;
	int32 SceneViewIndex;
};
}

UMoviePipelineAccumulationDOFPass::UMoviePipelineAccumulationDOFPass()
	: UMoviePipelineDeferredPassBase()
{
	PassIdentifier = FMoviePipelinePassIdentifier("AccumulationDOF");
}

UMoviePipelineAccumulationDOFPass::~UMoviePipelineAccumulationDOFPass()
{
	if (ApertureSampler)
	{
		ApertureSampler->Shutdown();
		ApertureSampler = nullptr;
	}
}

void UMoviePipelineAccumulationDOFPass::SetupImpl(const MoviePipeline::FMoviePipelineRenderPassInitSettings& InPassInitSettings)
{
	Super::SetupImpl(InPassInitSettings);

	// Allocate dedicated view state for injection renders.
	InjectionViewState.Allocate(InPassInitSettings.FeatureLevel);

	// Add Lumen scene data initialization
	if (InjectionViewState.GetReference() && GetWorld() && GetWorld()->Scene)
	{
		InjectionViewState.GetReference()->AddLumenSceneData(GetWorld()->Scene, 1.0f);
	}

	// Override LUT size to minimize banding
	SavedLUTSize = AccumulationDOFUtils::OverrideLUTSizeIfNeeded(bForceColorGradingLUTSize64);

	InitializeSampler();
}

void UMoviePipelineAccumulationDOFPass::TeardownImpl()
{
	if (ApertureSampler)
	{
		ApertureSampler->Shutdown();
		ApertureSampler = nullptr;
	}

	// Restore LUT size if it was overridden
	AccumulationDOFUtils::RestoreLUTSize(SavedLUTSize);
	SavedLUTSize = 0;

	CachedCineCameraComponent.Reset();
	CachedDOFComponent.Reset();
	CaptureExtension.Reset();
	InjectionExtension.Reset();
	InjectionViewState.Destroy();

	Super::TeardownImpl();
}

void UMoviePipelineAccumulationDOFPass::RenderSample_GameThreadImpl(const FMoviePipelineRenderPassMetrics& InSampleState)
{
	UMoviePipelineImagePassBase::RenderSample_GameThreadImpl(InSampleState);

	// Cache motion blur fraction for this frame.
	CachedMotionBlurFraction = InSampleState.OutputState.TimeData.MotionBlurFraction;

	// Determine if spatiotemporal mode is active
	const bool bSpatiotemporalMode = bSpatiotemporalSampling && InSampleState.OutputState.TemporalSampleCount > 1;

	// In spatiotemporal mode, only update camera state on first temporal sample to avoid
	// resetting accumulation mid-frame when camera parameters (like focus) change
	const bool bShouldUpdateCamera = !bSpatiotemporalMode || InSampleState.OutputState.IsFirstTemporalSample();
	if (bShouldUpdateCamera)
	{
		UpdateCameraDependentState();
	}

	if (!ApertureSampler || !ApertureSampler->IsInitialized())
	{
		UE_LOG(LogAccumulationDOFMRQ, Error, TEXT("ApertureSampler not initialized"));
		return;
	}

	// During warmup frames, render a single sample to prime temporal history
	if (InSampleState.bDiscardResult)
	{
		const int32 CameraIndex = 0;
		AccumulationDOF::FDeferredPassRenderStatePayload Payload;
		Payload.CameraIndex = CameraIndex;
		Payload.TileIndex = InSampleState.TileIndexes;
		Payload.SceneViewIndex = 0;

		// Render center sample for warmup

		CurrentApertureSampleIndex = bSpatiotemporalMode ?
			ApertureSampler->GetCenterSampleIndex() : 0;

		FMoviePipelineRenderPassMetrics SampleMetrics = GetRenderPassMetricsForCamera(CameraIndex, InSampleState);
		SampleMetrics.OutputState.CameraIndex = CameraIndex;

		TSharedPtr<FSceneViewFamilyContext> ViewFamily = CalculateViewFamily(SampleMetrics, &Payload);

		if (ViewFamily.IsValid())
		{
			TWeakObjectPtr<UTextureRenderTarget2D> ViewRenderTarget = GetOrCreateViewRenderTarget(SampleMetrics.BackbufferSize, &Payload);
			if (ViewRenderTarget.IsValid())
			{
				FRenderTarget* RenderTarget = ViewRenderTarget->GameThread_GetRenderTargetResource();

				if (RenderTarget && ViewFamily->Views.Num() > 0)
				{
					FSceneView* View = const_cast<FSceneView*>(ViewFamily->Views[0]);
					FCanvas Canvas = FCanvas(RenderTarget, nullptr, GetPipeline()->GetWorld(), View->GetFeatureLevel(), FCanvas::CDM_DeferDrawing, 1.0f);
					GetRendererModule().BeginRenderingViewFamily(&Canvas, ViewFamily.Get());
				}
			}
		}

		CurrentApertureSampleIndex = -1;

		return;
	}

	if (bSpatiotemporalMode)
	{
		RenderSamples_Spatiotemporal(InSampleState);
	}
	else
	{
		RenderSamples(InSampleState);
	}
}

void UMoviePipelineAccumulationDOFPass::RenderSamples_Spatiotemporal(const FMoviePipelineRenderPassMetrics& InSampleState)
{
	const int32 TemporalIndex    = InSampleState.OutputState.TemporalSampleIndex;
	const int32 TemporalCount    = InSampleState.OutputState.TemporalSampleCount;
	const bool bIsFirstTemporal  = InSampleState.OutputState.IsFirstTemporalSample();
	const bool bIsLastTemporal   = InSampleState.OutputState.IsLastTemporalSample();
	const int32 ActualNumSamples = ApertureSampler->GetActualNumSamples();

	if (ActualNumSamples <= 0 || TemporalCount <= 0)
	{
		return;
	}

	// Detect new frame
	const int32 CurrentFrame = InSampleState.OutputState.OutputFrameNumber;
	if (CurrentFrame != LastOutputFrameNumber)
	{
		LastOutputFrameNumber = CurrentFrame;
	}

	// Reset accumulation on first temporal sample of frame
	if (bIsFirstTemporal)
	{
		ApertureSampler->ResetAccumulation();
	}

	// Determine aperture sample distribution across temporal samples

	int32 StartApertureIndex, EndApertureIndex;

	if (TemporalCount < ActualNumSamples)
	{
		// Spread all aperture samples across temporal samples evenly

		const int32 BaseCount = ActualNumSamples / TemporalCount;
		const int32 Remainder = ActualNumSamples % TemporalCount;

		const int32 SamplesThisTemporal = (TemporalIndex < Remainder) ? (BaseCount + 1) : BaseCount;

		if (TemporalIndex < Remainder)
		{
			StartApertureIndex = TemporalIndex * (BaseCount + 1);
		}
		else
		{
			StartApertureIndex = Remainder * (BaseCount + 1) + (TemporalIndex - Remainder) * BaseCount;
		}

		EndApertureIndex = StartApertureIndex + SamplesThisTemporal;
	}
	else if (TemporalCount == ActualNumSamples)
	{
		// 1:1 mapping
		StartApertureIndex = TemporalIndex;
		EndApertureIndex = TemporalIndex + 1;
	}
	else
	{
		// Oversampling - cycle through aperture samples

		const int32 ApertureSampleIndex = TemporalIndex % ActualNumSamples;

		StartApertureIndex = ApertureSampleIndex;
		EndApertureIndex = ApertureSampleIndex + 1;
	}

	// Setup common rendering state

	const int32 CameraIndex = 0;

	FMoviePipelinePassIdentifier PassIdentifierForCurrentCamera;

	PassIdentifierForCurrentCamera.Name = PassIdentifier.Name;
	PassIdentifierForCurrentCamera.CameraName = GetCameraName(CameraIndex);

	AccumulationDOF::FDeferredPassRenderStatePayload Payload;

	Payload.CameraIndex = CameraIndex;
	Payload.TileIndex = InSampleState.TileIndexes;
	Payload.SceneViewIndex = 0;

	// Render all aperture samples assigned to this temporal sample
	for (int32 ApertureSampleIndex = StartApertureIndex; ApertureSampleIndex < EndApertureIndex; ++ApertureSampleIndex)
	{
		CurrentApertureSampleIndex = ApertureSampleIndex;

		RenderSingleApertureSample(ApertureSampleIndex, InSampleState, Payload);

		CurrentApertureSampleIndex = -1;
	}

	// Finalize accumulation on last temporal sample and submit result
	if (bIsLastTemporal)
	{
		ApertureSampler->FinalizeAccumulation();

		// Render injection pass and submit our accumulated result to MRQ
		RenderInjectionAndSubmit(InSampleState, PassIdentifierForCurrentCamera);
	}

	// Note: We only submit the final accumulation
}

void UMoviePipelineAccumulationDOFPass::RenderSamples(const FMoviePipelineRenderPassMetrics& InSampleState)
{
	const int32 ActualNumSamples = ApertureSampler->GetActualNumSamples();

	// Reset accumulation for new frame
	ApertureSampler->ResetAccumulation();

	// Get camera info for pass identifier

	const int32 CameraIndex = 0; // Primary camera only for now

	FMoviePipelinePassIdentifier PassIdentifierForCurrentCamera;
	PassIdentifierForCurrentCamera.Name = PassIdentifier.Name;
	PassIdentifierForCurrentCamera.CameraName = GetCameraName(CameraIndex);

	// Create payload for view family calculation
	AccumulationDOF::FDeferredPassRenderStatePayload Payload;
	Payload.CameraIndex = CameraIndex;
	Payload.TileIndex = InSampleState.TileIndexes;
	Payload.SceneViewIndex = 0;

	// Render all aperture samples in a loop
	for (int32 SampleIndex = 0; SampleIndex < ActualNumSamples; ++SampleIndex)
	{
		CurrentApertureSampleIndex = SampleIndex;
		RenderSingleApertureSample(SampleIndex, InSampleState, Payload);
	}

	// Reset sample index and capture extension after all samples rendered
	CurrentApertureSampleIndex = -1;
	CaptureExtension.Reset();

	// Finalize accumulation
	ApertureSampler->FinalizeAccumulation();

	// Render injection pass and submit to MRQ
	RenderInjectionAndSubmit(InSampleState, PassIdentifierForCurrentCamera);
}

void UMoviePipelineAccumulationDOFPass::RenderSingleApertureSample(
	int32 SampleIndex,
	const FMoviePipelineRenderPassMetrics& InSampleState,
	AccumulationDOF::FDeferredPassRenderStatePayload& Payload)
{
	const int32 CameraIndex = Payload.CameraIndex;

	// Create SVE to capture scene color
	UTextureRenderTarget2D* SampleRT = ApertureSampler->GetSampleRT();

	if (SampleRT)
	{
		FAccumulationDOFSVESettings SVESettings = FAccumulationDOFSVESettings::FromCineCameraComponent(CachedCineCameraComponent.Get());

		CaptureExtension = MakeShared<FAccumulationDOFSceneViewExtension, ESPMode::ThreadSafe>(
			SampleRT,
			EAccumulationDOFSVEMode::Capture,
			SVESettings
		);

		// Apply DOF splats if size is > 0
		const float EffectiveDOFSplatSize = GetEffectiveDOFSplatSize();

		if (EffectiveDOFSplatSize > UE_KINDA_SMALL_NUMBER)
		{
			const AccumulationDOFUtils::FCameraParams& CamParams = ApertureSampler->GetConfig().NumSamples > 0 ?
				AccumulationDOFUtils::ExtractCameraParams(CachedCineCameraComponent.Get()) :
				AccumulationDOFUtils::FCameraParams();

			const float DOFSplatsFStop = AccumulationDOFMath::ComputeDOFSplatsFStop(
				CamParams.ApertureRadiusCm,
				CamParams.FocalLengthMm,
				EffectiveDOFSplatSize
			);

			const float SafeSqueezeFactor = FMath::Max(CamParams.SqueezeFactor, UE_KINDA_SMALL_NUMBER);
			if (DOFSplatsFStop > UE_KINDA_SMALL_NUMBER)
			{
				const float SensorWidthMm = CamParams.SensorWidthMm / SafeSqueezeFactor;
				const bool bForceNeutralBokeh = true;

				CaptureExtension->SetDOFSplatsSettings(DOFSplatsFStop, CamParams.FocusDistanceCm, SensorWidthMm, CamParams.SqueezeFactor, bForceNeutralBokeh);
			}
		}
	}
	else
	{
		CaptureExtension.Reset();
	}

	// Create view family for this aperture sample
	FMoviePipelineRenderPassMetrics SampleMetrics = GetRenderPassMetricsForCamera(CameraIndex, InSampleState);
	SampleMetrics.OutputState.CameraIndex = CameraIndex;

	bInCapturePass = true;
	TSharedPtr<FSceneViewFamilyContext> ViewFamily = CalculateViewFamily(SampleMetrics, &Payload);
	bInCapturePass = false;

	if (!ViewFamily.IsValid())
	{
		UE_LOG(LogAccumulationDOFMRQ, Error, TEXT("Failed to create view family for sample %d"), SampleIndex);
		CaptureExtension.Reset();
		return;
	}

	TWeakObjectPtr<UTextureRenderTarget2D> ViewRenderTarget = GetOrCreateViewRenderTarget(SampleMetrics.BackbufferSize, &Payload);

	if (!ViewRenderTarget.IsValid())
	{
		UE_LOG(LogAccumulationDOFMRQ, Error, TEXT("Failed to get view render target for sample %d"), SampleIndex);
		CaptureExtension.Reset();
		return;
	}

	FRenderTarget* RenderTarget = ViewRenderTarget->GameThread_GetRenderTargetResource();

	if (!RenderTarget)
	{
		UE_LOG(LogAccumulationDOFMRQ, Error, TEXT("Failed to get render target resource for sample %d"), SampleIndex);
		CaptureExtension.Reset();
		return;
	}

	if (ViewFamily->Views.Num() == 0)
	{
		UE_LOG(LogAccumulationDOFMRQ, Error, TEXT("ViewFamily has no views for sample %d"), SampleIndex);
		CaptureExtension.Reset();
		return;
	}

	// Render the scene with off-axis projection
	FSceneView* View = const_cast<FSceneView*>(ViewFamily->Views[0]);

	const int32 ActualNumSamples = ApertureSampler->GetActualNumSamples();

	// If MRQ set a frame index override, combine it with aperture sample index for uniqueness.
	// Uses modulo to prevent int32 overflow.
	if (View->OverrideFrameIndexValue.IsSet())
	{
		const int64 BaseFrameIndex = View->OverrideFrameIndexValue.GetValue();
		const int64 CombinedIndex = BaseFrameIndex * static_cast<int64>(ActualNumSamples) + SampleIndex;
		View->OverrideFrameIndexValue = static_cast<int32>(CombinedIndex & 0x7FFFFFFF);
	}

	// Control when temporal history update with bWorldIsPaused

	const bool bIsFirstApertureSample = (SampleIndex == 0);
	const bool bIsLastApertureSample = (SampleIndex == ActualNumSamples - 1);

	ETemporalHistoryMode HistoryMode = ETemporalHistoryMode::LastSampleOnly;

	if (bOverrideTemporalHistoryMode)
	{
		HistoryMode = TemporalHistoryMode;
	}
	else if (CachedDOFComponent.IsValid())
	{
		HistoryMode = CachedDOFComponent->TemporalHistoryMode;
	}

	switch (HistoryMode)
	{
	case ETemporalHistoryMode::AllSamplesUpdate:

		ViewFamily->bWorldIsPaused = false;
		break;

	case ETemporalHistoryMode::FirstSampleOnly:

		ViewFamily->bWorldIsPaused = !bIsFirstApertureSample;
		break;

	case ETemporalHistoryMode::LastSampleOnly:

		ViewFamily->bWorldIsPaused = !bIsLastApertureSample;
		break;

	case ETemporalHistoryMode::NoSamplesUpdate:

		ViewFamily->bWorldIsPaused = true;
		break;

	default:
		checkNoEntry();
		break;
	}

	FCanvas Canvas = FCanvas(RenderTarget, nullptr, GetPipeline()->GetWorld(), View->GetFeatureLevel(), FCanvas::CDM_DeferDrawing, 1.0f);

	GetRendererModule().BeginRenderingViewFamily(&Canvas, ViewFamily.Get());

	// Capture SceneFringeIntensity from first sample
	if (SampleIndex == 0 && CaptureExtension.IsValid())
	{
		const float CapturedValue = CaptureExtension->GetCapturedSceneFringeIntensity();
		if (FMath::Abs(CapturedValue - CachedSceneFringeIntensity) > UE_KINDA_SMALL_NUMBER)
		{
			CachedSceneFringeIntensity = CapturedValue;
		}
	}

	// Save individual sample if debug option enabled

	if (bSaveDebugEXR && SampleRT)
	{
		FlushRenderingCommands();

		FString SamplesDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("AccumulationDOF_MRQ_Debug/Samples"));
		IFileManager::Get().MakeDirectory(*SamplesDir, true);
		FString Filename = FString::Printf(TEXT("Sample_%04d.exr"), SampleIndex);
		UKismetRenderingLibrary::ExportRenderTarget(this, SampleRT, SamplesDir, Filename);
	}

	// Accumulate
	const FVector2f ApertureOffset = ApertureSampler->GetApertureOffset(SampleIndex);
	ApertureSampler->AccumulateExternalSample(SampleIndex, ApertureOffset);

	// Release memory periodically
	if (((SampleIndex + 1) % AccumulationDOFUtils::RenderingMemoryFlushBatchSize) == 0)
	{
		AccumulationDOFUtils::ReleaseRenderingMemory();
	}

	CaptureExtension.Reset();
}

void UMoviePipelineAccumulationDOFPass::RenderInjectionAndSubmit(
	const FMoviePipelineRenderPassMetrics& InSampleState,
	const FMoviePipelinePassIdentifier& PassIdentifierForCurrentCamera)
{
	const int32 CameraIndex = 0;
	const bool bSpatiotemporalMode = bSpatiotemporalSampling && InSampleState.OutputState.TemporalSampleCount > 1;

	// Get our accumulated result for injection
	UTextureRenderTarget2D* NormalizedRT = ApertureSampler->GetAccumulatedResult();

	if (!NormalizedRT)
	{
		UE_LOG(LogAccumulationDOFMRQ, Error, TEXT("No normalized render target available for injection pass"));
		return;
	}

	// Determine motion blur setting
	const bool bMotionBlurEnabled = bMotionBlur && !FMath::IsNearlyZero(CachedMotionBlurFraction);

	// Create injection extension
	{
		// Choose injection mode based on motion blur
		const EAccumulationDOFSVEMode InjectionMode = bMotionBlurEnabled
			? EAccumulationDOFSVEMode::InjectViaTemporalUpscaler
			: EAccumulationDOFSVEMode::Inject;

		// Create injection extension
		InjectionExtension = MakeShared<FAccumulationDOFSceneViewExtension, ESPMode::ThreadSafe>(
			NormalizedRT,
			InjectionMode
		);

		// Only allow engine's chromatic aberration if we didn't apply our own spectral / multi-band version of it.

		const bool bUseSpectralLateralCA =
			CachedDOFComponent.IsValid() ?
			CachedDOFComponent->bSpectralLateralChromaticAberration
			: true;

		const bool bAppliedOurSpectralCA = bUseSpectralLateralCA && (CachedSceneFringeIntensity > UE_KINDA_SMALL_NUMBER);
		InjectionExtension->SetAllowSceneFringe(!bAppliedOurSpectralCA);
	}

	bInInjectionPass = true;

	AccumulationDOF::FDeferredPassRenderStatePayload Payload;
	Payload.CameraIndex = CameraIndex;
	Payload.TileIndex = InSampleState.TileIndexes;
	Payload.SceneViewIndex = 0;

	FMoviePipelineRenderPassMetrics InjectionMetrics = GetRenderPassMetricsForCamera(CameraIndex, InSampleState);
	InjectionMetrics.OutputState.CameraIndex = CameraIndex;

	TSharedPtr<FSceneViewFamilyContext> ViewFamily = CalculateViewFamily(InjectionMetrics, &Payload);
	bInInjectionPass = false;

	if (!ViewFamily.IsValid())
	{
		InjectionExtension.Reset();
		UE_LOG(LogAccumulationDOFMRQ, Error, TEXT("Failed to create view family for injection pass"));
		return;
	}

	TWeakObjectPtr<UTextureRenderTarget2D> ViewRenderTarget = GetOrCreateViewRenderTarget(InjectionMetrics.BackbufferSize, &Payload);

	if (!ViewRenderTarget.IsValid())
	{
		InjectionExtension.Reset();
		UE_LOG(LogAccumulationDOFMRQ, Error, TEXT("Failed to get view render target for injection pass"));
		return;
	}

	FRenderTarget* RenderTarget = ViewRenderTarget->GameThread_GetRenderTargetResource();

	if (!RenderTarget)
	{
		InjectionExtension.Reset();
		UE_LOG(LogAccumulationDOFMRQ, Error, TEXT("Failed to get render target resource for injection pass"));
		return;
	}

	if (ViewFamily->Views.Num() == 0)
	{
		InjectionExtension.Reset();
		UE_LOG(LogAccumulationDOFMRQ, Error, TEXT("ViewFamily has no views for injection pass"));
		return;
	}

	FSceneView* View = const_cast<FSceneView*>(ViewFamily->Views[0]);

	FCanvas Canvas = FCanvas(RenderTarget, nullptr, GetPipeline()->GetWorld(), View->GetFeatureLevel(), FCanvas::CDM_DeferDrawing, 1.0f);
	GetRendererModule().BeginRenderingViewFamily(&Canvas, ViewFamily.Get());

	InjectionExtension.Reset();

	// Submit to MRQ accumulator

	FMoviePipelineRenderPassMetrics SubmissionState = InSampleState;

	if (bSpatiotemporalMode)
	{
		// We've accumulated internally across temporal samples, so we tell MRQ this is a complete frame
		SubmissionState.OutputState.TemporalSampleIndex = 0;
		SubmissionState.OutputState.TemporalSampleCount = 1;
	}

	PostRendererSubmission(SubmissionState, PassIdentifierForCurrentCamera, GetOutputFileSortingOrder(), Canvas);

	// Save debug EXR if enabled
	if (bSaveDebugEXR && InSampleState.OutputState.IsLastTemporalSample())
	{
		SaveDebugEXR(InSampleState.OutputState.OutputFrameNumber);
	}
}

AccumulationDOF::FApertureSamplerConfig UMoviePipelineAccumulationDOFPass::BuildSamplerConfig() const
{
	AccumulationDOF::FApertureSamplerConfig Config;

	UMoviePipeline* Pipeline = GetPipeline();
	if (!Pipeline)
	{
		return Config;
	}

	Config.World = Pipeline->GetWorld();

	// Calculate resolution, taking into account number of tiles
	{
		const TArray<UMoviePipelineExecutorShot*>& ActiveShotList = Pipeline->GetActiveShotList();
		const int32 CurrentShotIndex = Pipeline->GetCurrentShotIndex();
		if (!ActiveShotList.IsValidIndex(CurrentShotIndex))
		{
			return Config;
		}
		UMoviePipelineExecutorShot* CurrentShot = ActiveShotList[CurrentShotIndex];

		FIntPoint FullResolution = GetOverscannedResolutionForCamera(0);
		UMoviePipelineHighResSetting* HighResSettings = Pipeline->FindOrAddSettingForShot<UMoviePipelineHighResSetting>(CurrentShot);

		if (HighResSettings && HighResSettings->TileCount > 1)
		{
			FIntPoint TileSize = FIntPoint(
				FMath::CeilToInt(static_cast<float>(FullResolution.X) / static_cast<float>(HighResSettings->TileCount)),
				FMath::CeilToInt(static_cast<float>(FullResolution.Y) / static_cast<float>(HighResSettings->TileCount))
			);
			Config.Resolution = HighResSettings->CalculatePaddedBackbufferSize(TileSize);
		}
		else
		{
			Config.Resolution = FullResolution;
		}

		const UMoviePipelineCameraSetting* CameraSettings = Pipeline->FindOrAddSettingForShot<UMoviePipelineCameraSetting>(CurrentShot);

		if (CameraSettings && CameraSettings->bOverrideCameraOverscan)
		{
			Config.OverscanFraction = FMath::Clamp(CameraSettings->OverscanPercentage, 0.0f, 1.0f);
		}
		else if (Pipeline->HasCachedCameraOverscan(0))
		{
			Config.OverscanFraction = Pipeline->GetCachedCameraOverscan(0);
		}
	}

	// Sampling settings
	Config.NumSamples = GetEffectiveNumApertureSamples();
	Config.Mode = AccumulationDOF::EApertureSamplerMode::OneShot;

	// Get settings from component if available
	if (CachedDOFComponent.IsValid())
	{
		Config.SamplingPattern                     = CachedDOFComponent->SamplingPattern;
		Config.DOFSplatSize	                       = GetEffectiveDOFSplatSize();
		Config.AxialChromaticAberrationIntensity   = CachedDOFComponent->AxialChromaticAberrationIntensity;
		Config.AxialChromaticAberrationNumBands    = CachedDOFComponent->AxialChromaticAberrationNumBands;
		Config.bSpectralLateralChromaticAberration = CachedDOFComponent->bSpectralLateralChromaticAberration;
		Config.W040                                = CachedDOFComponent->W040;
		Config.BokehTexture                        = CachedDOFComponent->BokehTexture;
		Config.bEnableBokehTexture                 = CachedDOFComponent->bEnableBokehTexture;
		Config.WeightChannel                       = CachedDOFComponent->WeightChannel;
		Config.TintStrength                        = CachedDOFComponent->TintStrength;
		Config.BokehEdgeSoftness                   = CachedDOFComponent->BokehEdgeSoftness;
		Config.TemporalHistoryMode                 = CachedDOFComponent->TemporalHistoryMode;
		Config.bUseJitterAA                        = CachedDOFComponent->bUseJitterAA;
	}
	else
	{
		Config.SamplingPattern = EApertureSamplingPattern::Hexaweb;
		Config.DOFSplatSize = GetEffectiveDOFSplatSize();
	}

	if (bOverrideTemporalHistoryMode)
	{
		Config.TemporalHistoryMode = TemporalHistoryMode;
	}

	Config.bUnifyWithTemporalSamples = bSpatiotemporalSampling;
	Config.ViewModeIndex = VMI_Lit;

	return Config;
}

AccumulationDOF::FApertureSamplerCameraState UMoviePipelineAccumulationDOFPass::BuildCameraState() const
{
	AccumulationDOF::FApertureSamplerCameraState State;

	State.CineCameraComponent = CachedCineCameraComponent;

	if (CachedCineCameraComponent.IsValid())
	{
		if (AActor* Owner = CachedCineCameraComponent->GetOwner())
		{
			State.CameraLocation = Owner->GetActorLocation();
			State.CameraRotation = Owner->GetActorRotation();
		}

		State.bInitialized = true;
	}

	State.SceneFringeIntensity = CachedSceneFringeIntensity;

	return State;
}

void UMoviePipelineAccumulationDOFPass::InitializeSampler()
{
	// Find camera first
	CachedCineCameraComponent = FindCineCameraComponent();
	FindAccumulationDOFComponent();

	// Build config and camera state
	AccumulationDOF::FApertureSamplerConfig Config = BuildSamplerConfig();
	AccumulationDOF::FApertureSamplerCameraState CameraState = BuildCameraState();

	// Create and initialize sampler
	ApertureSampler = NewObject<UApertureSampler>(this);

	if (!ApertureSampler->Initialize(Config, CameraState))
	{
		UE_LOG(LogAccumulationDOFMRQ, Error, TEXT("Failed to initialize ApertureSampler"));

		ApertureSampler->Shutdown();
		ApertureSampler = nullptr;

		return;
	}
}

void UMoviePipelineAccumulationDOFPass::UpdateCameraDependentState()
{
	// Update cached camera component
	if (!CachedCineCameraComponent.IsValid())
	{
		CachedCineCameraComponent = FindCineCameraComponent();
		FindAccumulationDOFComponent();
	}

	// Update sampler's camera state
	if (ApertureSampler && CachedCineCameraComponent.IsValid())
	{
		AccumulationDOF::FApertureSamplerCameraState CameraState = BuildCameraState();
		ApertureSampler->UpdateCameraState(CameraState);
		bCameraParamsInitialized = true;
	}
	else if (!bCameraParamsInitialized)
	{
		UE_LOG(LogAccumulationDOFMRQ, Warning, TEXT("No CineCameraActor found. Using default values."));
		bCameraParamsInitialized = true;
	}
}

void UMoviePipelineAccumulationDOFPass::GatherOutputPassesImpl(TArray<FMoviePipelinePassIdentifier>& ExpectedRenderPasses)
{
	Super::GatherOutputPassesImpl(ExpectedRenderPasses);
}

void UMoviePipelineAccumulationDOFPass::ValidateStateImpl()
{
	Super::ValidateStateImpl();

	if (bOverrideNumApertureSamples && NumApertureSamples < 1)
	{
		UE_LOG(LogAccumulationDOFMRQ, Warning, TEXT("NumApertureSamples must be at least 1. Using 1."));
		NumApertureSamples = 1;
	}
}

#if WITH_EDITOR
FText UMoviePipelineAccumulationDOFPass::GetDisplayText() const
{
	return NSLOCTEXT("MovieRenderPipeline", "AccumulationDOFPassSetting_DisplayName", "Accumulation Depth of Field");
}

FText UMoviePipelineAccumulationDOFPass::GetFooterText(UMoviePipelineExecutorJob* InJob) const
{
	return FText::Format(
		NSLOCTEXT("MovieRenderPipeline", "AccumulationDOFPassSetting_FooterText_Override", "{0} aperture samples (override)"),
		FText::AsNumber(GetEffectiveNumApertureSamples())
	);
}
#endif

TSharedPtr<FSceneViewFamilyContext> UMoviePipelineAccumulationDOFPass::CalculateViewFamily(
	FMoviePipelineRenderPassMetrics& InOutSampleState,
	IViewCalcPayload* OptPayload)
{
	// Set ProjectionMatrixJitterAmount. This will later be applied via HackAddTemporalAAProjectionJitter.
	if (ApertureSampler && CurrentApertureSampleIndex >= 0 && !InOutSampleState.bCameraCut)
	{
		InOutSampleState.ProjectionMatrixJitterAmount = ApertureSampler->GetJitterForProjectionMatrix(
			CurrentApertureSampleIndex,
			InOutSampleState.BackbufferSize);
	}
	else
	{
		InOutSampleState.ProjectionMatrixJitterAmount = FVector2D::ZeroVector;
	}

	TSharedPtr<FSceneViewFamilyContext> ViewFamily = Super::CalculateViewFamily(InOutSampleState, OptPayload);

	if (!ViewFamily.IsValid())
	{
		return ViewFamily;
	}

	// Actual AA processing is controlled via AAMethod in BlendPostProcessSettings.
	ViewFamily->EngineShowFlags.SetTemporalAA(true);
	ViewFamily->EngineShowFlags.SetAntiAliasing(true);

	return ViewFamily;
}

void UMoviePipelineAccumulationDOFPass::GetViewShowFlags(FEngineShowFlags& OutShowFlag, EViewModeIndex& OutViewModeIndex) const
{
	OutShowFlag = FEngineShowFlags(EShowFlagInitMode::ESFIM_Game);
	OutViewModeIndex = VMI_Lit;

	const bool bDOFSplatsEnabled = GetEffectiveDOFSplatSize() > UE_KINDA_SMALL_NUMBER;
	OutShowFlag.SetDepthOfField(bDOFSplatsEnabled);

	const bool bMotionBlurEnabled = bMotionBlur && !FMath::IsNearlyZero(CachedMotionBlurFraction);

	// Enable motion blur ShowFlag actual motion blur is disabled for capture samples via MotionBlurAmount in BlendPostProcessSettings.
	OutShowFlag.SetMotionBlur(bMotionBlurEnabled);

	const bool bUseJitterAA = CachedDOFComponent.IsValid() ? CachedDOFComponent->bUseJitterAA : true;

	OutShowFlag.SetTemporalAA(!bUseJitterAA);
	OutShowFlag.SetAntiAliasing(!bUseJitterAA);
}

bool UMoviePipelineAccumulationDOFPass::IsAutoExposureAllowed(const FMoviePipelineRenderPassMetrics& InSampleState) const
{
	return Super::IsAutoExposureAllowed(InSampleState);
}

void UMoviePipelineAccumulationDOFPass::BlendPostProcessSettings(FSceneView* InView, FMoviePipelineRenderPassMetrics& InOutSampleState, IViewCalcPayload* OptPayload)
{
	Super::BlendPostProcessSettings(InView, InOutSampleState, OptPayload);

	const bool bUseJitterAA = CachedDOFComponent.IsValid() ? CachedDOFComponent->bUseJitterAA : true;
	const bool bCanUseTAA = !bUseJitterAA && InView->State != nullptr;
	InView->AntiAliasingMethod = bCanUseTAA ? AAM_TemporalAA : AAM_None;

	if (!bInInjectionPass)
	{
		InView->FinalPostProcessSettings.MotionBlurAmount = 0.0f;
		InView->FinalPostProcessSettings.bOverride_MotionBlurAmount = true;
	}

	if (bInInjectionPass)
	{
		const bool bUseSpectralLateralCA = CachedDOFComponent.IsValid() ?
			CachedDOFComponent->bSpectralLateralChromaticAberration 
			: true;

		const bool bAppliedOurSpectralCA = bUseSpectralLateralCA && (CachedSceneFringeIntensity > UE_KINDA_SMALL_NUMBER);

		if (bAppliedOurSpectralCA)
		{
			InView->FinalPostProcessSettings.SceneFringeIntensity = 0.0f;
		}
	}
}

UE::MoviePipeline::FImagePassCameraViewData UMoviePipelineAccumulationDOFPass::GetCameraInfo(
	FMoviePipelineRenderPassMetrics& InOutSampleState,
	IViewCalcPayload* OptPayload) const
{
	UE::MoviePipeline::FImagePassCameraViewData CameraData = Super::GetCameraInfo(InOutSampleState, OptPayload);

	// Apply projection and camera position offset for current aperture sample
	if (ApertureSampler && CurrentApertureSampleIndex >= 0 && CurrentApertureSampleIndex < ApertureSampler->GetActualNumSamples())
	{
		const FVector2f ApertureOffset = ApertureSampler->GetApertureOffset(CurrentApertureSampleIndex);

		// Offset camera position in the lens plane
		const FRotator CameraRotation = CameraData.ViewInfo.Rotation;
		const FVector CameraRight = FRotationMatrix(CameraRotation).GetUnitAxis(EAxis::Y);
		const FVector CameraUp = FRotationMatrix(CameraRotation).GetUnitAxis(EAxis::Z);

		CameraData.ViewInfo.Location += CameraRight * ApertureOffset.X + CameraUp * ApertureOffset.Y;

		FMatrix ProjectionMatrix;

		if (ApertureSampler->ComputeProjectionMatrix(CurrentApertureSampleIndex, -1.0f, ProjectionMatrix))
		{
			CameraData.bUseCustomProjectionMatrix = true;
			CameraData.CustomProjectionMatrix = ProjectionMatrix;
		}

		// Reset PreviousViewTransform that MRQ base class set to previous frame's center position.
		// With aperture sampling, keeping the center position gives Lumen false camera movement causing what looks like reprojection drift.
		CameraData.ViewInfo.PreviousViewTransform.Reset();
	}

	return CameraData;
}

void UMoviePipelineAccumulationDOFPass::AddViewExtensions(FSceneViewFamilyContext& InContext, FMoviePipelineRenderPassMetrics& InOutSampleState)
{
	Super::AddViewExtensions(InContext, InOutSampleState);

	if (bInCapturePass && CaptureExtension.IsValid())
	{
		InContext.ViewExtensions.Add(CaptureExtension.ToSharedRef());
	}

	if (bInInjectionPass && InjectionExtension.IsValid())
	{
		InContext.ViewExtensions.Add(InjectionExtension.ToSharedRef());
	}
}

FSceneViewStateInterface* UMoviePipelineAccumulationDOFPass::GetSceneViewStateInterface(IViewCalcPayload* OptPayload)
{
	// During injection pass, always use dedicated injection view state

	if (bInInjectionPass && InjectionViewState.GetReference())
	{
		return InjectionViewState.GetReference();
	}

	FSceneViewStateInterface* BaseState = Super::GetSceneViewStateInterface(OptPayload);

	return BaseState;
}

UCineCameraComponent* UMoviePipelineAccumulationDOFPass::FindCineCameraComponent()
{
	UWorld* World = GetPipeline() ? GetPipeline()->GetWorld() : nullptr;

	if (!World)
	{
		return nullptr;
	}

	APlayerController* PlayerController = World->GetFirstPlayerController();

	if (!PlayerController || !PlayerController->PlayerCameraManager)
	{
		return nullptr;
	}

	ACineCameraActor* CineCameraActor = Cast<ACineCameraActor>(PlayerController->PlayerCameraManager->GetViewTarget());

	if (!CineCameraActor)
	{
		return nullptr;
	}

	return CineCameraActor->GetCineCameraComponent();
}

UAccumulationDOFComponent* UMoviePipelineAccumulationDOFPass::FindAccumulationDOFComponent()
{
	if (CachedDOFComponent.IsValid())
	{
		return CachedDOFComponent.Get();
	}

	UWorld* World = GetPipeline() ? GetPipeline()->GetWorld() : nullptr;

	if (!World)
	{
		return nullptr;
	}

	APlayerController* PlayerController = World->GetFirstPlayerController();

	if (!PlayerController || !PlayerController->PlayerCameraManager)
	{
		return nullptr;
	}

	ACineCameraActor* CineCameraActor = Cast<ACineCameraActor>(PlayerController->PlayerCameraManager->GetViewTarget());

	if (!CineCameraActor)
	{
		return nullptr;
	}

	UAccumulationDOFComponent* DOFComponent = CineCameraActor->FindComponentByClass<UAccumulationDOFComponent>();

	if (DOFComponent)
	{
		CachedDOFComponent = DOFComponent;
	}

	return DOFComponent;
}

int32 UMoviePipelineAccumulationDOFPass::GetEffectiveNumApertureSamples() const
{
	if (bOverrideNumApertureSamples)
	{
		return NumApertureSamples;
	}

	if (CachedDOFComponent.IsValid())
	{
		return CachedDOFComponent->NumSamples;
	}

	return NumApertureSamples;
}

float UMoviePipelineAccumulationDOFPass::GetEffectiveDOFSplatSize() const
{
	if (bOverrideDOFSplatSize)
	{
		return DOFSplatSize;
	}

	if (CachedDOFComponent.IsValid())
	{
		return CachedDOFComponent->DOFSplatSize;
	}

	return DOFSplatSize;
}

void UMoviePipelineAccumulationDOFPass::SaveDebugEXR(int32 FrameNumber)
{
	FlushRenderingCommands();

	FString Directory = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("AccumulationDOF_MRQ_Debug"));
	IFileManager::Get().MakeDirectory(*Directory, true);

	// Save pre-PP result

	if (ApertureSampler)
	{
		UTextureRenderTarget2D* NormalizedRT = ApertureSampler->GetAccumulatedResult();
		if (NormalizedRT)
		{
			FString FilenamePrePP = FString::Printf(TEXT("MRQ_Frame%04d_PrePP.exr"), FrameNumber);
			UKismetRenderingLibrary::ExportRenderTarget(this, NormalizedRT, Directory, FilenamePrePP);

			UE_LOG(LogAccumulationDOFMRQ, Verbose, TEXT("Saved %s/%s"), *Directory, *FilenamePrePP);
		}
	}

	// Save post-PP result

	FIntPoint BackbufferSize = ApertureSampler ? ApertureSampler->GetConfig().Resolution : FIntPoint(1920, 1080);
	TWeakObjectPtr<UTextureRenderTarget2D> ViewRenderTarget = GetOrCreateViewRenderTarget(BackbufferSize, nullptr);

	if (ViewRenderTarget.IsValid())
	{
		FString FilenamePostPP = FString::Printf(TEXT("MRQ_Frame%04d_PostPP.exr"), FrameNumber);
		UKismetRenderingLibrary::ExportRenderTarget(this, ViewRenderTarget.Get(), Directory, FilenamePostPP);

		UE_LOG(LogAccumulationDOFMRQ, Verbose, TEXT("Saved %s/%s"), *Directory, *FilenamePostPP);
	}
}
