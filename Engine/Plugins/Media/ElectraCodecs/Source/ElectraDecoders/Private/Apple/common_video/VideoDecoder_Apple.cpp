// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "common_video/VideoDecoder_Apple.h"

#ifdef ELECTRA_DECODERS_ENABLE_APPLE
#include "common_video/VideoDecoderCommon_Apple.h"

#if PLATFORM_MAC
#include "Mac/MacSystemIncludes.h"
#endif
THIRD_PARTY_INCLUDES_START
#include <VideoToolbox/VideoToolbox.h>
THIRD_PARTY_INCLUDES_END

class FVideoDecoderFactoryApple : public IElectraCodecFactory, public IElectraCodecFactory::IProviderInformation
{
private:
	static constexpr uint32 Make4CC(const uint8 A, const uint8 B, const uint8 C, const uint8 D)
	{
		return (static_cast<uint32>(A) << 24) | (static_cast<uint32>(B) << 16) | (static_cast<uint32>(C) << 8) | static_cast<uint32>(D);
	}
public:
	FVideoDecoderFactoryApple()
	{
		if (!bRegisteredCodecs)
		{
#if PLATFORM_MAC || (PLATFORM_IOS && defined(__IPHONE_OS_VERSION_MAX_ALLOWED) && __IPHONE_OS_VERSION_MAX_ALLOWED >= 260200)
			if (@available(macOS 11.0, iOS 26.2, *))
			{
				VTRegisterSupplementalVideoDecoderIfAvailable(kCMVideoCodecType_VP9);
				VTRegisterSupplementalVideoDecoderIfAvailable(kCMVideoCodecType_AV1);
			}
#endif				
			bRegisteredCodecs = true;
		}
		bHaveVP9 = VTIsHardwareDecodeSupported(kCMVideoCodecType_VP9);
		bHaveAV1 = VTIsHardwareDecodeSupported(kCMVideoCodecType_AV1);
	}
	virtual ~FVideoDecoderFactoryApple()
	{}

	void GetConfigurationOptions(TMap<FString, FVariant>& OutOptions) const override
	{
		IElectraVideoDecoderCommon_Apple::GetConfigurationOptions(OutOptions);
	}

	int32 SupportsDecoding(TMap<FString, FVariant>& OutFormatInfo, const Electra::FCodecTypeFormat& InCodecFormat, const TMap<FString, FVariant>& InAdditionalOptions) const override
	{
		if (InCodecFormat.Type != Electra::FCodecTypeFormat::EType::Video || !InCodecFormat.Properties.IsType<Electra::FCodecTypeFormat::FVideo>())
		{
			return 0;
		}
		bool bIsSupported = false;
		bIsSupported |= InCodecFormat.FourCC == Make4CC('a','v','c','1') || InCodecFormat.FourCC == Make4CC('a','v','c','3');
		bIsSupported |= InCodecFormat.FourCC == Make4CC('h','v','c','1') || InCodecFormat.FourCC == Make4CC('h','e','v','1');
		bIsSupported |= InCodecFormat.FourCC == Make4CC('v','p','0','9') && bHaveVP9;
		bIsSupported |= InCodecFormat.FourCC == Make4CC('a','v','0','1') && bHaveAV1;
		if (!bIsSupported)
		{
			return 0;
		}
		const Electra::FCodecTypeFormat::FVideo& vid = InCodecFormat.Properties.Get<Electra::FCodecTypeFormat::FVideo>();
		const int64 NumLumaSamples = (int64)vid.Width * vid.Height;
		double fps = vid.FrameRate.IsValid() ? vid.FrameRate.AsDecimal() : 0.0;
		// Check if supported.
		TArray<IElectraVideoDecoderCommon_Apple::FSupportedConfiguration> Configs;
		IElectraVideoDecoderCommon_Apple::PlatformGetSupportedConfigurations(Configs, InCodecFormat.FourCC);
		bIsSupported = Configs.IsEmpty();
		for(int32 i=0; i<Configs.Num(); ++i)
		{
			const IElectraVideoDecoderCommon_Apple::FSupportedConfiguration& Cfg = Configs[i];
			if (Cfg.Profile == -1 || Cfg.Profile == vid.Profile.Profile)
			{
				if (Cfg.Profile >= 0 && vid.Profile.Level > Cfg.Level)
				{
					continue;
				}
				if (Cfg.LumaSamplesPerFrame && NumLumaSamples > Cfg.LumaSamplesPerFrame)
				{
					continue;
				}
				if (fps > 0.0 && Cfg.FramesPerSecond && fps > (double)Cfg.FramesPerSecond)
				{
					continue;
				}
				bIsSupported = true;
				break;
			}
		}
		return bIsSupported ? 10 : 0;
	}

	TSharedPtr<IElectraDecoder, ESPMode::ThreadSafe> CreateDecoder(const Electra::FCodecTypeFormat& InCodecFormat, const TMap<FString, FVariant>& InAdditionalOptions) override
	{
		return InCodecFormat.Properties.IsType<Electra::FCodecTypeFormat::FVideo>() ? IElectraVideoDecoderCommon_Apple::Create(InCodecFormat, InAdditionalOptions) : TSharedPtr<IElectraDecoder, ESPMode::ThreadSafe>();
	}


	const IProviderInformation& GetProviderInformation() const override
	{ return *this; }
	FString GetName() const override
	{ return FString(TEXT("Video Toolbox")); }
	FString GetVersion() const override
	{ return FString(); }
	FString GetImplementation() const override
	{ return FString(); }
	FString GetVendor() const override
	{ return(FString(TEXT("Apple"))); }

	static bool bRegisteredCodecs;
	static bool bHaveVP9;
	static bool bHaveAV1;
};
bool FVideoDecoderFactoryApple::bRegisteredCodecs = false;
bool FVideoDecoderFactoryApple::bHaveVP9 = false;
bool FVideoDecoderFactoryApple::bHaveAV1 = false;


TSharedPtr<IElectraCodecFactory, ESPMode::ThreadSafe> FVideoDecoderApple::CreateFactory()
{
	return MakeShared<FVideoDecoderFactoryApple, ESPMode::ThreadSafe>();
}

#endif
