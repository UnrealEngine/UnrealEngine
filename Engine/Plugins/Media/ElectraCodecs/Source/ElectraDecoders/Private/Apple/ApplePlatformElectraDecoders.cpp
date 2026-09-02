// Copyright Epic Games, Inc. All Rights Reserved.

#include "ApplePlatformElectraDecoders.h"
#include "IElectraCodecRegistry.h"

#ifdef ELECTRA_DECODERS_ENABLE_APPLE

#include "common_video/VideoDecoder_Apple.h"
#include "aac/AAC_AudioDecoder_Apple.h"

namespace PlatformElectraDecodersApple
{
	static TArray<TSharedPtr<IElectraCodecFactory, ESPMode::ThreadSafe>> Factories;
}

void FPlatformElectraDecodersApple::Startup()
{
}

void FPlatformElectraDecodersApple::Shutdown()
{
	PlatformElectraDecodersApple::Factories.Empty();
}

void FPlatformElectraDecodersApple::RegisterWithCodecFactory(IElectraCodecRegistry* InCodecFactoryToRegisterWith)
{
	check(InCodecFactoryToRegisterWith);
	if (InCodecFactoryToRegisterWith)
	{
		auto RegisterFactory = [&](TSharedPtr<IElectraCodecFactory, ESPMode::ThreadSafe> InFactory) -> void
		{
			if (InFactory.IsValid())
			{
				PlatformElectraDecodersApple::Factories.Emplace(InFactory);
				InCodecFactoryToRegisterWith->AddCodecFactory(InFactory);
			}
		};

		// Common video decoder for H.264, H.265, VP9 and AV1 (if available in hardware)
		RegisterFactory(FVideoDecoderApple::CreateFactory());
		// AAC audio decoder
		RegisterFactory(FAACAudioDecoderApple::CreateFactory());
	}
}

#endif
