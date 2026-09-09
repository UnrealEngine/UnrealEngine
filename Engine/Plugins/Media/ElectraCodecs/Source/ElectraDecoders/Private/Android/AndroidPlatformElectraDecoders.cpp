// Copyright Epic Games, Inc. All Rights Reserved.

#include "AndroidPlatformElectraDecoders.h"
#include "IElectraCodecRegistry.h"

#include "common_video/VideoDecoder_Android.h"
#include "common_video/VideoDecoderCapabilities_Android.h"
#include "aac/AAC_AudioDecoder_Android.h"

// Old decoder implementations, remove soon.
#include "h264/H264_VideoDecoder_Android.h"
#include "h265/H265_VideoDecoder_Android.h"
#include "vpx/VPx_VideoDecoder_Android.h"


namespace PlatformElectraDecodersAndroid
{
	static TArray<TSharedPtr<IElectraCodecFactory, ESPMode::ThreadSafe>> Factories;
}

void FPlatformElectraDecodersAndroid::Startup()
{
	// Ask the device which video decoders it has and what they are capable of.
	ElectraAndroidVideoCodecCapabilities::Startup();
}

void FPlatformElectraDecodersAndroid::Shutdown()
{
	PlatformElectraDecodersAndroid::Factories.Empty();
	ElectraAndroidVideoCodecCapabilities::Shutdown();
}

void FPlatformElectraDecodersAndroid::RegisterWithCodecFactory(IElectraCodecRegistry* InCodecFactoryToRegisterWith)
{
	check(InCodecFactoryToRegisterWith);
	if (InCodecFactoryToRegisterWith)
	{
		auto RegisterFactory = [&](TSharedPtr<IElectraCodecFactory, ESPMode::ThreadSafe> InFactory) -> void
		{
			if (InFactory.IsValid())
			{
				PlatformElectraDecodersAndroid::Factories.Emplace(InFactory);
				InCodecFactoryToRegisterWith->AddCodecFactory(InFactory);
			}
		};

		// Common video decoder for H.264, H.265, VP8, VP9 and AV1.
		RegisterFactory(FVideoDecoderAndroid::CreateFactory());
		// AAC audio decoder
		RegisterFactory(FAACAudioDecoderAndroid::CreateFactory());

		// Register old implementations for now. Remove soon.
		RegisterFactory(FH264VideoDecoderAndroid::CreateFactory());
		RegisterFactory(FH265VideoDecoderAndroid::CreateFactory());
		RegisterFactory(FVPxVideoDecoderAndroid::CreateFactory());
	}
}
