// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Graph/Renderers/MovieGraphImagePassBase.h"
#include "Graph/Nodes/MovieGraphDeferredPanoramicPassNode.h"

namespace UE::MovieGraph::Rendering
{

	class FMovieGraphPanoramicBlender : public UE::MovieGraph::IMovieGraphOutputMerger
	{
	public:
		FMovieGraphPanoramicBlender(TSharedPtr<UE::MovieGraph::IMovieGraphOutputMerger> InOutputMerger, const FIntPoint InOutputResolution)
		{
			OutputMerger = InOutputMerger;
		}

		static FMovieGraphOutputMergerFrame MovieGraphDummyOutputFrame;
		static TQueue<FMovieGraphOutputMergerFrame> MovieGraphDummyOutputQueue;

		virtual FMovieGraphOutputMergerFrame& AllocateNewOutputFrame_GameThread(const int32 InRenderedFrameNumber) override
		{
			// Unsupported, the main Output Builder should be the one tracking this.
			check(0);
			return MovieGraphDummyOutputFrame;
		}

		virtual FMovieGraphOutputMergerFrame& GetOutputFrame_GameThread(const int32 InRenderedFrameNumber) override
		{
			// Unsupported, the main Output Builder should be the one tracking this.
			check(0);
			return MovieGraphDummyOutputFrame;
		}
		virtual void OnCompleteRenderPassDataAvailable_AnyThread(TUniquePtr<FImagePixelData>&& InData)
		{
			UE_LOG(LogTemp, Warning, TEXT("OnCompleteRenderPassDataAvailable_AnyThread"));
		}
		virtual void OnSingleSampleDataAvailable_AnyThread(TUniquePtr<FImagePixelData>&& InData) override
		{
			// This is used for debug output, just pass it straight through.
			ensure(OutputMerger.IsValid());
			OutputMerger.Pin()->OnSingleSampleDataAvailable_AnyThread(MoveTemp(InData));
		}
		virtual void AbandonOutstandingWork() override
		{
			// Not implemented
			check(0);
		}
		virtual int32 GetNumOutstandingFrames() const
		{
			return 0; // temp
		}
		virtual TQueue<FMovieGraphOutputMergerFrame>& GetFinishedFrames()
		{
			// Not implemented
			check(0);
			return MovieGraphDummyOutputQueue;
		}

	private:
		TWeakPtr<UE::MovieGraph::IMovieGraphOutputMerger> OutputMerger;

	};

	struct MOVIERENDERPIPELINERENDERPASSES_API FMovieGraphDeferredPanoramicPass : public FMovieGraphImagePassBase
	{
		FMovieGraphDeferredPanoramicPass();

		// FMovieGraphImagePassBase Interface
		virtual void Setup(TWeakObjectPtr<UMovieGraphDefaultRenderer> InRenderer, TWeakObjectPtr<UMovieGraphImagePassBaseNode> InRenderPassNode, const FMovieGraphRenderPassLayerData& InLayer) override;
		virtual void Teardown() override;
		virtual UMovieGraphImagePassBaseNode* GetParentNode(UMovieGraphEvaluatedConfig* InConfig) const override;
		virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
		virtual TSharedRef<::MoviePipeline::IMoviePipelineAccumulationArgs> GetOrCreateAccumulator(TObjectPtr<UMovieGraphDefaultRenderer> InGraphRenderer, const UE::MovieGraph::FMovieGraphSampleState& InSampleState) const override;
		virtual FAccumulatorSampleFunc GetAccumulateSampleFunction() const override;
		virtual void GatherOutputPasses(UMovieGraphEvaluatedConfig* InConfig, TArray<FMovieGraphRenderDataIdentifier>& OutExpectedPasses) const override;
		virtual FName GetBranchName() const;
		// ~FMovieGraphImagePassBase Interface

		// FMovieGraphDeferredPass Interface
		virtual void Render(const FMovieGraphTraversalContext& InFrameTraversalContext, const FMovieGraphTimeStepData& InTimeData) override;
		// ~FMovieGraphDeferredPass Interface

	protected:
		virtual bool ShouldDiscardOutput(const TSharedRef<FSceneViewFamilyContext>& InFamily, const UE::MovieGraph::DefaultRenderer::FCameraInfo& InCameraInfo) const;
		virtual FSceneViewStateInterface* GetSceneViewState(UMovieGraphDeferredPanoramicNode* ParentNodeThisFrame, int32_t PaneX, int32_t PaneY);

	protected:
		// A view state for each Pane (if History Per Pane is enabled)
		TArray<FSceneViewStateReference> PaneViewStates;

		// When using an auto exposure render pass, holds view states for 6 cube faces
		TArray<FSceneViewStateReference> AutoExposureViewStates;

		TPimplPtr<FSceneViewStateSystemMemoryMirror> SystemMemoryMirror;
		bool bHasPrintedRenderingInfo = false;
		bool bHasPrintedWarnings = false;
		FMovieGraphRenderDataIdentifier RenderDataIdentifier;
		FMovieGraphRenderPassLayerData LayerData;
		TSharedPtr<FMovieGraphPanoramicBlender> PanoramicOutputBlender;
		
	};
}