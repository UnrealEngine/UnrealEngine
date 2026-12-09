// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "common_video/VideoDecoder_Android.h"
#include "common_video/VideoDecoderCommon_Android.h"
#include "common_video/VideoDecoderCapabilities_Android.h"

#include "ElectraDecodersUtils.h"
#include "AndroidPlatformElectraDecoders.h"


#include "HAL/IConsoleManager.h"
namespace PlatformElectraDecodersAndroid
{
TAutoConsoleVariable<bool> CVarElectraDecoderAndroidUseCommonImpl(
	TEXT("ElectraDecoders.AndroidUseCommonImpl"),
	true,
	TEXT("Use new or old implementation\n")
	TEXT(" true: use new common implementation, false to use old"),
	ECVF_Default);
}

class FVideoDecoderFactoryAndroid : public IElectraCodecFactory, public IElectraCodecFactory::IProviderInformation
{
public:
	virtual ~FVideoDecoderFactoryAndroid()
	{}

	void GetConfigurationOptions(TMap<FString, FVariant>& OutOptions) const override
	{
		IElectraVideoDecoderCommon_Android::GetConfigurationOptions(OutOptions);
	}

	int32 SupportsDecoding(TMap<FString, FVariant>& OutFormatInfo, const Electra::FCodecTypeFormat& InCodecFormat, const TMap<FString, FVariant>& InAdditionalOptions) const override
	{
		if (!PlatformElectraDecodersAndroid::CVarElectraDecoderAndroidUseCommonImpl.GetValueOnAnyThread())
		{
			return 0;
		}

		if (InCodecFormat.Type != Electra::FCodecTypeFormat::EType::Video || !InCodecFormat.Properties.IsType<Electra::FCodecTypeFormat::FVideo>())
		{
			return 0;
		}
		if (!FPlatformElectraDecodersAndroid::IsOutputFormatSupported(InCodecFormat, /* bSupportsCpuYuvOutput */ true))
		{
			return 0;
		}
		const EElectraAndroidVideoCodec Codec = IElectraVideoDecoderCommon_Android::GetCodecFrom4CC(InCodecFormat.FourCC);
		if (Codec == EElectraAndroidVideoCodec::Undefined)
		{
			return 0;
		}
		// When we know which decoders this device has and it does not have one for this codec
		// there is nothing to check.
		const FElectraAndroidVideoCodecCapabilities* Caps = nullptr;
		if (ElectraAndroidVideoCodecCapabilities::Get(Caps, Codec) && !Caps)
		{
			return 0;
		}

		const Electra::FCodecTypeFormat::FVideo& vid = InCodecFormat.Properties.Get<Electra::FCodecTypeFormat::FVideo>();
		const int64 NumLumaSamples = (int64)vid.Width * vid.Height;
		double fps = vid.FrameRate.IsValid() ? vid.FrameRate.AsDecimal() : 0.0;
		// Check if supported.
		TArray<IElectraVideoDecoderCommon_Android::FSupportedConfiguration> Configs;
		IElectraVideoDecoderCommon_Android::PlatformGetSupportedConfigurations(Configs, InCodecFormat.FourCC);
		bool bIsSupported = Configs.IsEmpty();
		for(int32 i=0; i<Configs.Num(); ++i)
		{
			const IElectraVideoDecoderCommon_Android::FSupportedConfiguration& Cfg = Configs[i];
			if (Cfg.Profile == -1 || Cfg.Profile == (int32)vid.Profile.Profile)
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
		return bIsSupported ? 5 : 0;
	}

	TSharedPtr<IElectraDecoder, ESPMode::ThreadSafe> CreateDecoder(const Electra::FCodecTypeFormat& InCodecFormat, const TMap<FString, FVariant>& InAdditionalOptions) override
	{
		return InCodecFormat.Properties.IsType<Electra::FCodecTypeFormat::FVideo>() ? IElectraVideoDecoderCommon_Android::Create(InCodecFormat, InAdditionalOptions) : TSharedPtr<IElectraDecoder, ESPMode::ThreadSafe>();
	}


	const IProviderInformation& GetProviderInformation() const override
	{ return *this; }
	FString GetName() const override
	{ return FString(TEXT("Android")); }
	FString GetVersion() const override
	{ return(FString()); }
	FString GetImplementation() const override
	{ return(FString()); }
	FString GetVendor() const override
	{ return(FString()); }
};


TSharedPtr<IElectraCodecFactory, ESPMode::ThreadSafe> FVideoDecoderAndroid::CreateFactory()
{
	return MakeShared<FVideoDecoderFactoryAndroid, ESPMode::ThreadSafe>();
}
