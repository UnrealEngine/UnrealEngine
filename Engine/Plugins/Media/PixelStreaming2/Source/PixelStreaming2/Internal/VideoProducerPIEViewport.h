// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RHIFwd.h"
#include "VideoProducerViewportBase.h"

namespace UE::PixelStreaming2
{
	/**
	 * An extension of the back buffer input that can handle PIE sessions. Primarily to be used in blueprints
	 */
	class PIXELSTREAMING2_API FVideoProducerPIEViewport : public FVideoProducerViewportBase
	{
	public:
		static TSharedPtr<FVideoProducerPIEViewport> Create();
		virtual ~FVideoProducerPIEViewport() = default;

		virtual FString ToString() override;

	protected:
		virtual bool ShouldCaptureViewport() override;

	private:
		FVideoProducerPIEViewport() = default;
 
		void OnPreTick(float DeltaTime);
	};
} // namespace UE::PixelStreaming2