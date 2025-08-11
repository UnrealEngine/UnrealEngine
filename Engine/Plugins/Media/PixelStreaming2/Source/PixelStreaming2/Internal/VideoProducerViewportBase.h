// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RHIFwd.h"
#include "VideoProducer.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

namespace UE::PixelStreaming2
{
	/**
	 * A base video producer for streaming a target viewport by way of cropping the entire backbuffer to the size of the viewport widget. 
	 * 
	 * 
	 * Implementations MUST set the TargetViewport and TargetWidget and then call CalculateCaptureRegion at least once to configure the captured region.
	 * Additionally, implementations MUST override ShouldCaptureViewport with an optional check to prevent OnBackBufferReadyToPresent from sending frames.
	 */
	class PIXELSTREAMING2_API FVideoProducerViewportBase : public FVideoProducer
	{
	public:
		virtual ~FVideoProducerViewportBase() = default;

		virtual bool IsFrameAlreadyCopied() override;

    protected:
        FVideoProducerViewportBase() = default;

        // Viewport specific implementations should override this method with their own check
        virtual bool ShouldCaptureViewport();

        void CalculateCaptureRegion(TSharedRef<SViewport> Viewport, TSharedRef<SWindow> Window);
		void OnBackBufferReadyToPresent(SWindow& Window, const FTextureRHIRef& BackBuffer);

        FIntRect CaptureRect;
		FCriticalSection CaptureRectCS;

        TWeakPtr<SViewport> TargetViewport;
		TWeakPtr<SWindow> TargetWindow;
	};
} // namespace UE::PixelStreaming2