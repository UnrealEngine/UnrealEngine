// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Android/AndroidElectraDecodersPlatformResources.h"
#include "Misc/ScopeLock.h"

#include "ElectraDecodersModule.h"
#include "IElectraDecoderOutputVideo.h"
#include "ElectraDecodersUtils.h"
#include "MediaDecoderOutput.h"
#include "MediaVideoDecoderOutput.h"
#include "ElectraTextureSample.h"
#include "Android/AndroidPlatformMisc.h"
#include "RHI.h"

#include <atomic>



namespace ElectraCodecResourcesAndroid
{
	// Android MediaFormat constants are not MPEG code points. Merge only reported values.
	class FCpuYuvColorimetry final : public IVideoDecoderColorimetry
	{
	public:
		FMPEGDefinition Definition;
		const FMPEGDefinition* GetMPEGDefinition() const override
		{
			return &Definition;
		}
	};

	static FCriticalSection Lock;
	static TMap<int64, TWeakPtr<FElectraTextureSamplePool, ESPMode::ThreadSafe>> HandlerMap;
	std::atomic<int64> NextPoolID { 0 };


	class FDecoderResourceInstance : public FElectraDecodersPlatformResourcesAndroid::IDecoderResourceInstance
	{
	public:
		FDecoderResourceInstance(int64 InResourceID)
		{
			FScopeLock lock(&ElectraCodecResourcesAndroid::Lock);
			if (ElectraCodecResourcesAndroid::HandlerMap.Contains(InResourceID))
			{
				TexturePool = ElectraCodecResourcesAndroid::HandlerMap[InResourceID];
			}
		}

		virtual ~FDecoderResourceInstance()
		{
		}

		void RequestSurface(TWeakPtr<ISurfaceRequestCallback, ESPMode::ThreadSafe> InRequestCallback) override
		{
			TSharedPtr<ISurfaceRequestCallback, ESPMode::ThreadSafe> ReqCB = InRequestCallback.Pin();
			if (ReqCB)
			{
				TSharedPtr<FElectraTextureSamplePool, ESPMode::ThreadSafe> Pool = TexturePool.Pin();
				if (Pool)
				{
					if (Pool->UsesCpuYuvOutput())
					{
						const bool bSupported = FAndroidMisc::GetAndroidBuildVersion() >= 29 && IsVulkanPlatform(GMaxRHIShaderPlatform);
						if (!bSupported)
						{
							UE_LOGF(LogElectraDecoders, Error, "Electra.AndroidUseCpuYuvOutputPath requires Android API 29+ and Vulkan");
						}
						ReqCB->OnNewSurface(bSupported ? ISurfaceRequestCallback::ESurfaceType::NoSurface : ISurfaceRequestCallback::ESurfaceType::Error, nullptr);
						return;
					}
					jobject Surface = (jobject) Pool->GetCodecSurface();
					ReqCB->OnNewSurface(Surface ? ISurfaceRequestCallback::ESurfaceType::Surface : ISurfaceRequestCallback::ESurfaceType::Error, Surface);
				}
				else
				{
					ReqCB->OnNewSurface(ISurfaceRequestCallback::ESurfaceType::Error, nullptr);
				}
			}
		}

	private:
		TWeakPtr<FElectraTextureSamplePool, ESPMode::ThreadSafe> TexturePool;
	};


}


int64 FElectraDecodersPlatformResourcesAndroid::RegisterOutputTexturePool(TSharedPtr<FElectraTextureSamplePool, ESPMode::ThreadSafe> InTexturePool)
{
	FScopeLock lock(&ElectraCodecResourcesAndroid::Lock);
	int64 PoolID = ++ElectraCodecResourcesAndroid::NextPoolID;
	ElectraCodecResourcesAndroid::HandlerMap.Add(PoolID, InTexturePool);
	return PoolID;
}

void FElectraDecodersPlatformResourcesAndroid::UnregisterOutputTexturePool(int64 InTexturePoolID)
{
	FScopeLock lock(&ElectraCodecResourcesAndroid::Lock);
	ElectraCodecResourcesAndroid::HandlerMap.Remove(InTexturePoolID);
}



FElectraDecodersPlatformResourcesAndroid::IDecoderResourceInstance* FElectraDecodersPlatformResourcesAndroid::CreateResourceInstance(int64 InResourceID)
{
	return new ElectraCodecResourcesAndroid::FDecoderResourceInstance(InResourceID);
}

void FElectraDecodersPlatformResourcesAndroid::ReleaseResourceInstance(IDecoderResourceInstance* InInstanceToRelease)
{
	ElectraCodecResourcesAndroid::FDecoderResourceInstance* Inst = static_cast<ElectraCodecResourcesAndroid::FDecoderResourceInstance*>(InInstanceToRelease);
	delete Inst;
}



FElectraDecodersPlatformResourcesAndroid::IDecoderPlatformResource* FElectraDecodersPlatformResourcesAndroid::CreatePlatformVideoResource(void* InOwnerHandle, const TMap<FString, FVariant> InOptions)
{
	return nullptr;
}

void FElectraDecodersPlatformResourcesAndroid::ReleasePlatformVideoResource(void* InOwnerHandle, IDecoderPlatformResource* InHandleToRelease)
{
}

bool FElectraDecodersPlatformResourcesAndroid::SetupOutputTextureSample(FString& OutErrorMessage, TSharedPtr<FElectraTextureSample, ESPMode::ThreadSafe> InOutTextureSampleToSetup, TSharedPtr<IElectraDecoderVideoOutput, ESPMode::ThreadSafe> InDecoderOutput, TSharedPtr<Electra::FParamDict, ESPMode::ThreadSafe> InOutBufferPropertes, IDecoderPlatformResource* InPlatformResource)
{
	if (!InOutTextureSampleToSetup.IsValid() || !InDecoderOutput.IsValid() || !InOutBufferPropertes.IsValid())// || !InPlatformResource)
	{
		OutErrorMessage = TEXT("Bad parameter");
		return false;
	}

	TMap<FString, FVariant> ExtraValues;
	InDecoderOutput->GetExtraValues(ExtraValues);

	FElectraVideoDecoderOutputCropValues Crop = InDecoderOutput->GetCropValues();
// TBD: Zero out the crop values for now since the output only consists of active pixels
//      here and we don't have to crop ourselves.
	Crop.Top = Crop.Left = Crop.Bottom = Crop.Right = 0;
	InOutBufferPropertes->Set(IDecoderOutputOptionNames::Width, Electra::FVariantValue((int64)InDecoderOutput->GetWidth()));
	InOutBufferPropertes->Set(IDecoderOutputOptionNames::Height, Electra::FVariantValue((int64)InDecoderOutput->GetHeight()));
	InOutBufferPropertes->Set(IDecoderOutputOptionNames::CropLeft, Electra::FVariantValue((int64)Crop.Left));
	InOutBufferPropertes->Set(IDecoderOutputOptionNames::CropRight, Electra::FVariantValue((int64)Crop.Right));
	InOutBufferPropertes->Set(IDecoderOutputOptionNames::CropTop, Electra::FVariantValue((int64)Crop.Top));
	InOutBufferPropertes->Set(IDecoderOutputOptionNames::CropBottom, Electra::FVariantValue((int64)Crop.Bottom));
	InOutBufferPropertes->Set(IDecoderOutputOptionNames::AspectRatio, Electra::FVariantValue((double)InDecoderOutput->GetAspectRatioW() / (double)InDecoderOutput->GetAspectRatioH()));
	InOutBufferPropertes->Set(IDecoderOutputOptionNames::AspectW, Electra::FVariantValue((int64)InDecoderOutput->GetAspectRatioW()));
	InOutBufferPropertes->Set(IDecoderOutputOptionNames::AspectH, Electra::FVariantValue((int64)InDecoderOutput->GetAspectRatioH()));
	InOutBufferPropertes->Set(IDecoderOutputOptionNames::FPSNumerator, Electra::FVariantValue((int64)InDecoderOutput->GetFrameRateNumerator()));
	InOutBufferPropertes->Set(IDecoderOutputOptionNames::FPSDenominator, Electra::FVariantValue((int64)InDecoderOutput->GetFrameRateDenominator()));
	InOutBufferPropertes->Set(IDecoderOutputOptionNames::PixelEncoding, Electra::FVariantValue((int64)EElectraTextureSamplePixelEncoding::Native));
	InOutBufferPropertes->Set(IDecoderOutputOptionNames::PixelDataScale, Electra::FVariantValue((double)ElectraDecodersUtil::GetVariantValueSafeDouble(ExtraValues, TEXT("pix_datascale"), 1.0)));

	int32 NumBits = InDecoderOutput->GetNumberOfBits();
	EPixelFormat PixFmt = static_cast<EPixelFormat>(ElectraDecodersUtil::GetVariantValueSafeI64(ExtraValues, TEXT("pixfmt"), (int64)((NumBits > 8)  ? EPixelFormat::PF_A2B10G10R10 : EPixelFormat::PF_B8G8R8A8)));
	int32 Pitch = static_cast<int32>(ElectraDecodersUtil::GetVariantValueSafeI64(ExtraValues, TEXT("pitch"), (int64)InDecoderOutput->GetDecodedWidth() * ((NumBits > 8) ? 2 : 1)));

	InOutBufferPropertes->Set(IDecoderOutputOptionNames::PixelFormat, Electra::FVariantValue((int64)PixFmt));
	InOutBufferPropertes->Set(IDecoderOutputOptionNames::Pitch, Electra::FVariantValue((int64)Pitch));
	InOutBufferPropertes->Set(IDecoderOutputOptionNames::BitsPerComponent, Electra::FVariantValue((int64)NumBits));


	if (void* Handle = InDecoderOutput->GetPlatformOutputHandle(EElectraDecoderPlatformOutputHandleType::CpuYuvOutput))
	{
		TSharedPtr<IElectraCpuYuvOutput, ESPMode::ThreadSafe> Output = *static_cast<TSharedPtr<IElectraCpuYuvOutput, ESPMode::ThreadSafe>*>(Handle);
		TSharedRef<ElectraCodecResourcesAndroid::FCpuYuvColorimetry, ESPMode::ThreadSafe> Color = MakeShared<ElectraCodecResourcesAndroid::FCpuYuvColorimetry, ESPMode::ThreadSafe>();
		if (InOutBufferPropertes->HaveKey(IDecoderOutputOptionNames::Colorimetry))
		{
			TSharedPtr<const IVideoDecoderColorimetry, ESPMode::ThreadSafe> Existing = InOutBufferPropertes->GetValue(IDecoderOutputOptionNames::Colorimetry).GetSharedPointer<const IVideoDecoderColorimetry>();
			const IVideoDecoderColorimetry::FMPEGDefinition* Definition = Existing.IsValid() ? Existing->GetMPEGDefinition() : nullptr;
			if (Definition)
			{
				Color->Definition = *Definition;
			}
		}
		TSharedPtr<const IVideoDecoderHDRInformation> HDRInfo;
		if (InOutBufferPropertes->HaveKey(IDecoderOutputOptionNames::HDRInfo))
		{
			HDRInfo = InOutBufferPropertes->GetValue(IDecoderOutputOptionNames::HDRInfo).GetSharedPointer<const IVideoDecoderHDRInformation>();
		}
		// The player publishes an HDR object for any MDCV, CLLI or alt-transfer SEI; only the type says it is HDR.
		const bool bHasHDRInfo = HDRInfo.IsValid() && HDRInfo->GetHDRType() != IVideoDecoderHDRInformation::EType::Unknown;
		const int32 Standard = ElectraDecodersUtil::GetVariantValueSafeI64(ExtraValues, TEXT("android_color_standard"), 0);
		const int32 Range = ElectraDecodersUtil::GetVariantValueSafeI64(ExtraValues, TEXT("android_color_range"), 0);
		const int32 Transfer = ElectraDecodersUtil::GetVariantValueSafeI64(ExtraValues, TEXT("android_color_transfer"), 0);
		if (Color->Definition.TransferCharacteristics == 16 || Color->Definition.TransferCharacteristics == 18 ||
			Transfer == 6 || Transfer == 7 || bHasHDRInfo)
		{
			OutErrorMessage = TEXT("CPU YUV output supports SDR only; HDR is unsupported");
			Output->Fail(*OutErrorMessage);
			return false;
		}
		switch (Standard)
		{
			case 1:
				Color->Definition.ColourPrimaries = 1;
				Color->Definition.MatrixCoefficients = 1;
				break;
			case 2:
				Color->Definition.ColourPrimaries = 5;
				Color->Definition.MatrixCoefficients = 5;
				break;
			case 4:
				Color->Definition.ColourPrimaries = 6;
				Color->Definition.MatrixCoefficients = 6;
				break;
			case 6:
				Color->Definition.ColourPrimaries = 9;
				Color->Definition.MatrixCoefficients = 9;
				break;
		}
		if (Range == 1 || Range == 2)
		{
			Color->Definition.VideoFullRangeFlag = Range == 1 ? 1 : 0;
		}
		if (Transfer == 1)
		{
			Color->Definition.TransferCharacteristics = 8;
		}
		else if (Transfer == 3)
		{
			Color->Definition.TransferCharacteristics = 1;
		}
		TSharedPtr<const IVideoDecoderColorimetry, ESPMode::ThreadSafe> MergedColor = Color;
		InOutBufferPropertes->Set(IDecoderOutputOptionNames::Colorimetry, Electra::FVariantValue(MergedColor));
		InOutTextureSampleToSetup->SetCpuYuvOutput(MoveTemp(Output));
	}
	InOutTextureSampleToSetup->InitializeCommon(*InOutBufferPropertes);
	if (!InOutTextureSampleToSetup->Initialize())
	{
		OutErrorMessage = FString::Printf(TEXT("SetupOutputTextureSampleFromBuffer(): Failed to initialize texture sample"));
		return false;
	}
	if (!InOutTextureSampleToSetup->FinishInitialization())
	{
		OutErrorMessage = FString::Printf(TEXT("SetupOutputTextureSampleFromBuffer(): Failed to finalize texture sample"));
		return false;
	}
	return true;
}

