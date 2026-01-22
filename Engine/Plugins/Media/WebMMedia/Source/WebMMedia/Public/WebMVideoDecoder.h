// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_WEBM_LIBS

#include "Templates/SharedPointer.h"
#include "MediaShaders.h"

THIRD_PARTY_INCLUDES_START
#include <vpx/vpx_decoder.h>
#include <vpx/vp8dx.h>
THIRD_PARTY_INCLUDES_END

class IWebMSamplesSink;
class FWebMMediaTextureSample;
class FWebMMediaTextureSamplePool;
struct FWebMFrame;

class FWebMVideoDecoder
{
public:
	WEBMMEDIA_API FWebMVideoDecoder(IWebMSamplesSink& InSamples);
	WEBMMEDIA_API ~FWebMVideoDecoder();

public:
	WEBMMEDIA_API bool Initialize(const char* CodecName);
	WEBMMEDIA_API void DecodeVideoFramesAsync(const TArray<TSharedPtr<FWebMFrame, ESPMode::ThreadSafe>>& VideoFrames);
	WEBMMEDIA_API bool IsBusy() const;

private:
	struct FConvertParams
	{
		TSharedPtr<FWebMMediaTextureSample, ESPMode::ThreadSafe> VideoSample;
		const vpx_image_t* Image;
	};

	enum class ECodec
	{
		Unknown,
		VP8,
		VP9
	};

	vpx_codec_ctx_t Context;
	FCriticalSection PreviousContextsLock;
	TArray<vpx_codec_ctx_t> PreviousContexts;
	vpx_codec_dec_cfg_t CodecConfig {};
	TUniquePtr<FWebMMediaTextureSamplePool> VideoSamplePool;
	TRefCountPtr<FRHITexture> DecodedY;
	TRefCountPtr<FRHITexture> DecodedU;
	TRefCountPtr<FRHITexture> DecodedV;
	FGraphEventRef VideoDecodingTask;
	IWebMSamplesSink& Samples;
	ECodec Codec;
	int64 CurrentSequenceIndex;
	bool bTexturesCreated;
	bool bIsInitialized;

	bool InitializeInternal(FString InCodecName);
	void ConvertYUVToRGBAndSubmit(FRHICommandListImmediate& RHICmdList, const FConvertParams& Params);
	void DoDecodeVideoFrames(const TArray<TSharedPtr<FWebMFrame, ESPMode::ThreadSafe>>& VideoFrames);
	void CreateTextures(FRHICommandListBase& RHICmdList, const vpx_image_t* Image);
	void Close();
	void ResetPendingDecoders();
};

#endif // WITH_WEBM_LIBS
