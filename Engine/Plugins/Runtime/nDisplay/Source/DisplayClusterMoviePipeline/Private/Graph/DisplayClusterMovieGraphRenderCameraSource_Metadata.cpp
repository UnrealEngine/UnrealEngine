// Copyright Epic Games, Inc. All Rights Reserved.

#include "Graph/DisplayClusterMovieGraphRenderCameraSource.h"

#include "Components/DisplayClusterCameraComponent.h"
#include "Render/Projection/IDisplayClusterProjectionPolicy.h"

#include "DisplayClusterMoviePipelineViewportCameraInfo.h"

#include "Graph/MovieGraphDefaultRenderer.h"
#include "MoviePipelineUtils.h"

namespace UE::DisplayClusterMovieGraph
{
	/**
	 * Populates nDisplay format tokens and file metadata.
	 *
	 * @param InCameraInfo             Camera info ref
	 * @param InRenderDataIdentifier   Identifies the render pass; used to build the metadata key prefix.
	 * @param InOutFileMetadata        Map receiving per-file metadata key/value pairs.
	 * @param InOutFormatArgs          Map receiving output path format token/value pairs.
	 */
	static void GetFormatResolveArgsFromCameraInfo(
		const UE::DisplayClusterMoviePipeline::FViewportCameraInfo& InCameraInfo,
		const FMovieGraphRenderDataIdentifier& InRenderDataIdentifier,
		TMap<FString, FString>& InOutFileMetadata,
		TMap<FString, FString>& InOutFormatArgs)
	{
		const FString StereoEyeId = InCameraInfo.GetStereoEyeName();

		InOutFormatArgs.Add(TEXT("ndisplay_dcra"),       InCameraInfo.ClusterInfo.RootActorName);
		InOutFormatArgs.Add(TEXT("ndisplay_dcra_class"), InCameraInfo.ClusterInfo.RootActorClassName);

		InOutFormatArgs.Add(TEXT("ndisplay_node"),      InCameraInfo.ClusterNodeInfo.Id);
		InOutFormatArgs.Add(TEXT("ndisplay_node_host"), InCameraInfo.ClusterNodeInfo.Host);

		InOutFormatArgs.Add(TEXT("ndisplay_viewport"),     InCameraInfo.ViewportId);
		InOutFormatArgs.Add(TEXT("ndisplay_viewport_eye"), StereoEyeId);

		if (!InCameraInfo.IsActive())
		{
			// do not produce metadata for dummy camera info.
			return;
		}

		const FString MetadataPrefix = UE::MoviePipeline::GetMetadataPrefixPath(InRenderDataIdentifier);

		// metadata for multilayer should be in json format?
		InOutFileMetadata.Add(FString::Printf(TEXT("%s/ndisplay/dcra"), *MetadataPrefix), InCameraInfo.ClusterInfo.RootActorName);
		InOutFileMetadata.Add(FString::Printf(TEXT("%s/ndisplay/dcra/class"), *MetadataPrefix), InCameraInfo.ClusterInfo.RootActorClassName);

		InOutFileMetadata.Add(FString::Printf(TEXT("%s/ndisplay/node"), *MetadataPrefix), InCameraInfo.ClusterNodeInfo.Id);
		InOutFileMetadata.Add(FString::Printf(TEXT("%s/ndisplay/node/host"), *MetadataPrefix), InCameraInfo.ClusterNodeInfo.Host);

		InOutFileMetadata.Add(FString::Printf(TEXT("%s/ndisplay/viewport"), *MetadataPrefix), InCameraInfo.ViewportId);

		// Optionally add tag for eye
		if (InCameraInfo.bStereoRendering)
		{
			InOutFileMetadata.Add(FString::Printf(TEXT("%s/ndisplay/viewport/eye"), *MetadataPrefix), StereoEyeId);
		}
	}

	/**
	 * Appends the nDisplay output path tokens contributed by this viewport.
	 * Always adds {ndisplay_dcra}, {ndisplay_node}, {ndisplay_viewport};
	 * Also adds {ndisplay_viewport_eye} for stereo viewports.
	 *
	 * @param InCameraInfo         Camera info ref
	 * @param OutCameraNameTokens  Array to append the token strings to.
	 */
	static void GetCameraNameTokenOverridesFromCameraInfo(
		const UE::DisplayClusterMoviePipeline::FViewportCameraInfo& InCameraInfo,
		TArray<FString>& OutCameraNameTokens)
	{
		OutCameraNameTokens.Append({
			TEXT("{ndisplay_dcra}"),
			TEXT("{ndisplay_node}"),
			TEXT("{ndisplay_viewport}")
			});

		if (InCameraInfo.bStereoRendering)
		{
			OutCameraNameTokens.Add(TEXT("{ndisplay_viewport_eye}"));
		}
	}

	/**
	 * Appends per-sample spatial metadata.
	 *
	 * @param InViewport              nDisplay Viewport.
	 * @param InContextNum            Stereo context index (0 = mono/left eye, 1 = right eye).
	 * @param InOutMetadata           Map to receive the additional key/value metadata pairs.
	 * @param InRenderDataIdentifier  Identifies the render pass; used to build the metadata key prefix.
	 */
	static void UpdateSpatialSampleMetadata(
		IDisplayClusterViewport& InViewport,
		const int32 InContextNum,
		TMap<FString, FString>& InOutMetadata,
		const FMovieGraphRenderDataIdentifier& InRenderDataIdentifier)
	{
		if (!InViewport.GetContexts().IsValidIndex(InContextNum))
		{
			return;
		}

		const FString MetadataPrefix = UE::MoviePipeline::GetMetadataPrefixPath(InRenderDataIdentifier);

		// For stereo viewports, record the render-camera origin position of this eye.
		const bool bStereoRendering = InViewport.GetContexts().Num() > 1;
		if (bStereoRendering)
		{
			const FDisplayClusterViewport_Context& SrcContext = InViewport.GetContexts()[InContextNum];

			const FVector OriginLoc = SrcContext.ViewData.RenderLocation;
			InOutMetadata.Add(FString::Printf(TEXT("%s/originPos/x"), *MetadataPrefix), FString::SanitizeFloat(OriginLoc.X));
			InOutMetadata.Add(FString::Printf(TEXT("%s/originPos/y"), *MetadataPrefix), FString::SanitizeFloat(OriginLoc.Y));
			InOutMetadata.Add(FString::Printf(TEXT("%s/originPos/z"), *MetadataPrefix), FString::SanitizeFloat(OriginLoc.Z));
		}

		// Emit CineCamera metadata (focal length, aperture, focus distance, etc.) when the active camera is a CineCameraComponent.
		// Resolution order: DCRA ViewPoint component's target camera, then projection policy camera override (e.g. 'camera' policy type).
		{
			UCameraComponent* CameraComponent = nullptr;

			// Start with the camera resolved from the DCRA ViewPoint component.
			if (UDisplayClusterCameraComponent* ViewPointComponent = InViewport.GetViewPointCameraComponent(EDisplayClusterRootActorType::Scene))
			{
				CameraComponent = ViewPointComponent->GetTargetCameraComponent(InViewport.GetConfiguration());
			}

			// Projection policy may supply its own camera (e.g. 'camera' policy), which takes priority.
			if (InViewport.GetProjectionPolicy().IsValid())
			{
				if (UCameraComponent* CustomCameraComponent = InViewport.GetProjectionPolicy()->GetCameraComponent())
				{
					CameraComponent = CustomCameraComponent;
				}
			}

			// Only CineCameraComponents carry the extra cinematic properties we want to record.
			if (UCineCameraComponent* CineCameraComponent = Cast<UCineCameraComponent>(CameraComponent))
			{
				UE::MoviePipeline::GetMetadataFromCineCamera(CineCameraComponent, MetadataPrefix, InOutMetadata);
			}
		}
	}
} // namespace UE::DisplayClusterMovieGraph

//////////////////////////////////////////////////////////////////////////
// FDisplayClusterMovieGraphRenderCameraSource

void FDisplayClusterMovieGraphRenderCameraSource::ApplyCameraOverridesToSampleState(
	const int32 InCameraIndex,
	const FMovieGraphRenderDataIdentifier& InRenderDataIdentifier,
	UE::MovieGraph::FMovieGraphSampleState& InOutSampleState) const
{
	if (!CameraViewports.IsValidIndex(InCameraIndex))
	{
		return;
	}

	UE::DisplayClusterMovieGraph::GetFormatResolveArgsFromCameraInfo(CameraViewports[InCameraIndex], InRenderDataIdentifier, InOutSampleState.AdditionalFileMetadata, InOutSampleState.AdditionalFormatArgs);
	UE::DisplayClusterMovieGraph::GetCameraNameTokenOverridesFromCameraInfo(CameraViewports[InCameraIndex], InOutSampleState.CameraNameTokenOverrides);

	// Get viewport metadata.
	int32 ContextNum = 0;
	if (IDisplayClusterViewport* Viewport = FindViewport(InCameraIndex, ContextNum))
	{
		UE::DisplayClusterMovieGraph::UpdateSpatialSampleMetadata(*Viewport, ContextNum, InOutSampleState.AdditionalFileMetadata, InRenderDataIdentifier);
	}
}

void FDisplayClusterMovieGraphRenderCameraSource::GetFormatResolveArgs(const FMovieGraphRenderDataIdentifier& InRenderDataIdentifier, FMovieGraphResolveArgs& OutMergedFormatArgs)
{
	// Static function called by the editor UI to enumerate available filename tokens.
	// Uses dummy instances because no DCRA or live viewports are present in that context.
	static UE::DisplayClusterMoviePipeline::FViewportCameraInfo DummyCameraInfo;
	UE::DisplayClusterMovieGraph::GetFormatResolveArgsFromCameraInfo(DummyCameraInfo, InRenderDataIdentifier, OutMergedFormatArgs.FileMetadata, OutMergedFormatArgs.FilenameArguments);
}
