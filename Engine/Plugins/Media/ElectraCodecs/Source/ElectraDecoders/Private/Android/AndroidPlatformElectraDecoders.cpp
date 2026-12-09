// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AndroidPlatformElectraDecoders.h"
#include "IElectraCodecRegistry.h"
#include "HAL/IConsoleManager.h"
#include "Android/AndroidPlatformMisc.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "common_video/VideoDecoderCommon_Android.h"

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

bool FPlatformElectraDecodersAndroid::IsOutputFormatSupported(const Electra::FCodecTypeFormat& InCodecFormat, bool bSupportsCpuYuvOutput)
{
	// Must match the output mode selection in FElectraTextureSampleSupport.
	const TConsoleVariableData<int32>* CpuYuvOutputCVar = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("Electra.AndroidUseCpuYuvOutputPath"));
	const bool bCpuYuvOutputActive = CpuYuvOutputCVar && CpuYuvOutputCVar->GetValueOnAnyThread() != 0
		&& IsVulkanPlatform(GMaxRHIShaderPlatform) && FAndroidMisc::GetAndroidBuildVersion() >= 29;
	if (!bCpuYuvOutputActive)
	{
		return true;
	}
	if (!bSupportsCpuYuvOutput || InCodecFormat.Type != Electra::FCodecTypeFormat::EType::Video || !InCodecFormat.Properties.IsType<Electra::FCodecTypeFormat::FVideo>())
	{
		return false;
	}
	const Electra::FCodecTypeFormat::FVideo& Video = InCodecFormat.Properties.Get<Electra::FCodecTypeFormat::FVideo>();
	if (Video.BitDepth != 0 && Video.BitDepth != 8)
	{
		return false;
	}
	if (Video.OptColorInfo.IsSet() && (Video.OptColorInfo->transferCharacteristics == 16 || Video.OptColorInfo->transferCharacteristics == 18))
	{
		return false;
	}
	// Missing metadata is checked against the stream headers when creating the decoder.
	switch (IElectraVideoDecoderCommon_Android::GetCodecFrom4CC(InCodecFormat.FourCC))
	{
		case EElectraAndroidVideoCodec::AVC:
		{
			// Baseline, Main, Extended and High are 8-bit 4:2:0; High 10, 4:2:2 and 4:4:4 are above 100.
			return Video.Profile.Profile == 0 || Video.Profile.Profile <= 100;
		}
		case EElectraAndroidVideoCodec::HEVC:
		{
			// Main, Main 10, Main Still Picture, or any profile declaring Main compatibility. CompatibilityFlags
			// holds general_profile_compatibility_flag[j] at bit 31-j. 8-bit 4:2:0 is checked against the SPS.
			const bool bMainCompatible = (Video.Profile.CompatibilityFlags & (1u << 30)) != 0;
			return Video.Profile.Profile == 0 || (Video.Profile.Profile >= 1 && Video.Profile.Profile <= 3) || bMainCompatible;
		}
		case EElectraAndroidVideoCodec::VP9:
		{
			// VP9 chroma values 0 and 1 both describe 4:2:0, with different sample positions.
			return Video.Profile.Profile == 0 && (!Video.OptColorInfo.IsSet() || Video.OptColorInfo->chromaSubsampling <= 1);
		}
		default:
		{
			return false;
		}
	}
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
