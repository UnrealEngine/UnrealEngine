// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IPixelStreaming2VideoProducer.h"
#include "MediaCapture.h"

#define UE_API PIXELSTREAMING2_API

namespace UE::PixelStreaming2
{
	namespace VideoProducerIdentifiers
	{
		PIXELSTREAMING2_API extern const FString FVideoProducer;
		PIXELSTREAMING2_API extern const FString FVideoProducerBackBuffer;
		PIXELSTREAMING2_API extern const FString FVideoProducerMediaCapture;
		PIXELSTREAMING2_API extern const FString FVideoProducerPIEViewport;
		PIXELSTREAMING2_API extern const FString FVideoProducerRenderTarget;
	} // namespace VideoProducerIdentifiers

	class FVideoProducerUserData : public FMediaCaptureUserData, public FPixelCaptureUserData
	{
	public:
		FVideoProducerUserData() = default;

		uint64	ProductionBeginCycles = 0;
		uint64	ProductionEndCycles = 0;
		FString ProducerName = TEXT("");
	};

	class FVideoProducer : public IPixelStreaming2VideoProducer
	{
	public:
		static UE_API TSharedPtr<FVideoProducer> Create();
		virtual ~FVideoProducer() = default;

		DECLARE_EVENT_OneParam(FVideoProducer, FOnFramePushed, const IPixelCaptureInputFrame&);
		FOnFramePushed OnFramePushed;

		UE_API virtual void PushFrame(const IPixelCaptureInputFrame& InputFrame) override;

		UE_API virtual FString ToString() override;

		virtual bool IsFrameAlreadyCopied() { return false; }

	protected:
		FVideoProducer() = default;

		UE_API virtual ETextureCreateFlags GetTexCreateFlags();
	};

} // namespace UE::PixelStreaming2

#undef UE_API
