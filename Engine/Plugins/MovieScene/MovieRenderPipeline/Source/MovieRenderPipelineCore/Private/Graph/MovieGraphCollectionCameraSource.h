// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Graph/MovieGraphRenderCameraSource.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtrTemplates.h"

class FText;
class UCameraComponent;
class UMovieGraphEvaluatedConfig;
class UMovieGraphPipeline;
class UMoviePipelineExecutorShot;

namespace UE::MovieGraph::Private
{
	/**
	 * Returns true if InCamera's actor is hidden, or is a child actor of a hidden actor. Hidden cameras aren't rendered from the Camera Settings
	 * node's collections.
	 */
	bool IsCameraHidden(const UCameraComponent* InCamera);

	/**
	 * The cameras for a Render Camera Method of Collection: the cameras in the world that the Camera Settings node's collections matched when
	 * the shot was set up. The default renderer uses it in place of the sequence's cameras.
	 */
	struct FCollectionCameraSource final : FMovieGraphRenderCameraSource
	{
		/**
		 * Evaluates the collections of the Camera Settings node in InEvaluatedConfig (the evaluated graph for InShot) in InPipeline's world, and
		 * creates a source for the cameras that they match (see UMovieGraphCameraSettingNode::GetCamerasInCollections()). Returns null, and fills
		 * OutError with a message naming the shot, if no collections are enabled, an enabled collection isn't in the graph, or no camera is
		 * matched.
		 */
		static TSharedPtr<FCollectionCameraSource> Create(UMovieGraphPipeline* InPipeline, const UMoviePipelineExecutorShot* InShot, const UMovieGraphEvaluatedConfig* InEvaluatedConfig, FText& OutError);

		FCollectionCameraSource(UMovieGraphPipeline* InPipeline, TConstArrayView<UCameraComponent*> InCameras, TArray<FString> InCameraNames);

		//~ Begin FMovieGraphRenderCameraSource interface
		virtual void OnBeginFrame(const UMovieGraphPipeline* InMoviePipeline, const FMovieGraphTimeStepData* InTimeData) override;
		virtual int32 GetNumCameras() const override;
		virtual bool GetCameraName(const int32 InCameraIndex, FString& OutCameraName) const override;
		virtual bool GetCameraViewActor(const int32 InCameraIndex, AActor*& OutCameraActor) const override;
		virtual bool GetCameraComponent(const int32 InCameraIndex, UCameraComponent*& OutCameraComponent) const override;
		virtual bool GetCameraViewInfo(const int32 InCameraIndex, FMinimalViewInfo& OutViewInfo) const override;
		//~ End FMovieGraphRenderCameraSource interface

	private:
		/** The pipeline that renders the cameras, which is shut down if a camera is destroyed during the shot. */
		TWeakObjectPtr<UMovieGraphPipeline> WeakPipeline;

		/** The matched cameras, in render order. */
		TArray<TWeakObjectPtr<UCameraComponent>> Cameras;

		/** The names of the cameras in Cameras (in the same order), which stay available if a camera is destroyed. */
		TArray<FString> CameraNames;

		/** The engine frame (GFrameCounter) in which each camera's view was last fetched, so that a frame only advances a camera's state once. */
		mutable TArray<uint64> LastViewFrames;

		/** True once a destroyed camera has shut the render down, so that it's only reported once. */
		bool bHasReportedMissingCamera = false;
	};
}
