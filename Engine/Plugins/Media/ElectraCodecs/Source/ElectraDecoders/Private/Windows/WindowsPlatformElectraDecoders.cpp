// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WindowsPlatformElectraDecoders.h"
#include "IElectraCodecRegistry.h"
#include "ElectraDecodersModule.h"

#include "h264/H264_VideoDecoder_Windows.h"
#include "h265/H265_VideoDecoder_Windows.h"
#include "aac/AAC_AudioDecoder_Windows.h"

#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "RHI.h"
#include "Templates/RefCounting.h"
#include "HAL/IConsoleManager.h"

#include "Microsoft/AllowMicrosoftPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include "mfapi.h"
#include "mferror.h"
#include "mftransform.h"
THIRD_PARTY_INCLUDES_END
#include "Microsoft/HideMicrosoftPlatformTypes.h"

namespace PlatformElectraDecodersWindows
{
	static TArray<TSharedPtr<IElectraCodecFactory, ESPMode::ThreadSafe>> Factories;
	static bool bMFInitialized = false;

#ifdef ELECTRA_DECODERS_ENABLE_DX
	static FCriticalSection DecoderTransformAvailableLock;
	static TMap<FPlatformElectraDecodersWindows::EDecoderTransformType, bool> DecoderTransformAvailable;
	static bool bDoNotProbeTransform = false;
	FAutoConsoleVariableRef CVarElectraDecoderDoNotProbeMFTransforms(
		TEXT("ElectraDecoders.bDoNotProbeMFTransforms"),
		bDoNotProbeTransform,
		TEXT("Skips probing if MediaFoundation decoder transforms can be instantiated."));


	// CLSID_CMSAACDecMFT, the transform the AAC decoder creates.
	static const GUID MSAACDecoderMFT = { 0x32d186a7, 0x218f, 0x4c75, { 0x88, 0x76, 0xdd, 0x77, 0x27, 0x3a, 0x89, 0x99 } };

	/*
		Media Foundation can enumerate a decoder transform that then fails to activate, for instance when an optional
		codec package is missing or a compatibility layer (such as Wine) provides the transform without a working
		decoder behind it. Factories registered for such a decoder claim support for streams they cannot play, which
		keeps the player from choosing a stream in another codec it could play. Creating the transform once is the
		only reliable test.
	*/
	static HRESULT TryCreateVideoDecoderTransform(const GUID& InVideoSubtype)
	{
		MFT_REGISTER_TYPE_INFO MediaInputInfo { MFMediaType_Video, InVideoSubtype };
		IMFActivate** ActivateObjects = nullptr;
		UINT32 NumActivateObjects = 0;
		HRESULT Result = MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER, MFT_ENUM_FLAG_SYNCMFT, &MediaInputInfo, nullptr, &ActivateObjects, &NumActivateObjects);
		if (FAILED(Result))
		{
			return Result;
		}
		if (NumActivateObjects == 0)
		{
			Result = MF_E_TOPO_CODEC_NOT_FOUND;
		}
		else
		{
			// The decoders activate the first enumerated transform, so that is the one to test.
			TRefCountPtr<IMFTransform> Decoder;
			Result = ActivateObjects[0]->ActivateObject(IID_PPV_ARGS(Decoder.GetInitReference()));
			if (SUCCEEDED(Result))
			{
				Decoder.SafeRelease();
				ActivateObjects[0]->ShutdownObject();
			}
		}
		for (UINT32 Index = 0; Index < NumActivateObjects; ++Index)
		{
			ActivateObjects[Index]->Release();
		}
		CoTaskMemFree(ActivateObjects);
		return Result;
	}

	static HRESULT TryCreateAACDecoderTransform()
	{
		TRefCountPtr<IMFTransform> Decoder;
		return CoCreateInstance(MSAACDecoderMFT, nullptr, CLSCTX_INPROC_SERVER, IID_IMFTransform, reinterpret_cast<void**>(Decoder.GetInitReference()));
	}
#endif
}


void FPlatformElectraDecodersWindows::Startup()
{
	// Minimum of Windows 8 required.
	if (!FPlatformMisc::VerifyWindowsVersion(6, 2))
	{
		UE_LOGF(LogElectraDecoders, Error, "Need at least Windows 8.0.");
		return;
	}
	// We need RHI to perform conversion from the decoder output.
	if (GDynamicRHI == nullptr || RHIGetInterfaceType() == ERHIInterfaceType::Null)
	{
		UE_LOGF(LogElectraDecoders, Log, "No or only dummy dynamic RHI detected, cannot use Electra decoders without RHI.");
		return;
	}

	// Prepare Microsoft's Media Foundation
	if (!(FPlatformProcess::GetDllHandle(TEXT("mf.dll"))
		&& FPlatformProcess::GetDllHandle(TEXT("mfplat.dll"))
		&& FPlatformProcess::GetDllHandle(TEXT("msmpeg2vdec.dll"))
		&& FPlatformProcess::GetDllHandle(TEXT("MSAudDecMFT.dll"))))
	{
		UE_LOGF(LogElectraDecoders, Warning, "Could not load Media Foundation. One or more of these dlls not found - mf.dll, mfplat.dll, msmpeg2vdec.dll, MSAudDecMFT.dll. Usually this indicators running on a Windows Server OS.");
		return;
	}
	HRESULT Result = MFStartup(MF_VERSION);
	if (FAILED(Result))
	{
		UE_LOGF(LogElectraDecoders, Error, "MFStartup failed with 0x%08x", Result);
		return;
	}
	PlatformElectraDecodersWindows::bMFInitialized = true;
}

void FPlatformElectraDecodersWindows::Shutdown()
{
	PlatformElectraDecodersWindows::Factories.Empty();

	if (PlatformElectraDecodersWindows::bMFInitialized)
	{
		PlatformElectraDecodersWindows::bMFInitialized = false;
		MFShutdown();
	}
}

void FPlatformElectraDecodersWindows::RegisterWithCodecFactory(IElectraCodecRegistry* InCodecFactoryToRegisterWith)
{
	check(InCodecFactoryToRegisterWith);
	if (InCodecFactoryToRegisterWith && PlatformElectraDecodersWindows::bMFInitialized)
	{
#ifdef ELECTRA_DECODERS_ENABLE_DX
		auto RegisterFactory = [&](TSharedPtr<IElectraCodecFactory, ESPMode::ThreadSafe> InFactory) -> void
		{
			if (InFactory.IsValid())
			{
				PlatformElectraDecodersWindows::Factories.Emplace(InFactory);
				InCodecFactoryToRegisterWith->AddCodecFactory(InFactory);
			}
		};

		// H.264 video decoder
		RegisterFactory(FH264VideoDecoderWindows::CreateFactory());
		// H.265 video decoder
		RegisterFactory(FH265VideoDecoderWindows::CreateFactory());
		// AAC audio decoder
		RegisterFactory(FAACAudioDecoderWindows::CreateFactory());
#endif
	}
}

bool FPlatformElectraDecodersWindows::IsDecoderTransformAvailable(FPlatformElectraDecodersWindows::EDecoderTransformType InDecoderTransformType)
{
#ifdef ELECTRA_DECODERS_ENABLE_DX
	if (PlatformElectraDecodersWindows::bDoNotProbeTransform)
	{
		return true;
	}
	FScopeLock lock(&PlatformElectraDecodersWindows::DecoderTransformAvailableLock);
	if (const bool* bState = PlatformElectraDecodersWindows::DecoderTransformAvailable.Find(InDecoderTransformType))
	{
		return *bState;
	}

	bool bTransformAvailable = false;

	// False when this thread already uses the other COM model. The transforms can still be created then, but there is nothing to uninitialize.
	const bool bCOMInitialized = FPlatformMisc::CoInitialize();
	switch(InDecoderTransformType)
	{
		case EDecoderTransformType::H_264:
		{
			bTransformAvailable = SUCCEEDED(PlatformElectraDecodersWindows::TryCreateVideoDecoderTransform(MFVideoFormat_H264));
			break;
		}
		case EDecoderTransformType::H_265:
		{
			bTransformAvailable = SUCCEEDED(PlatformElectraDecodersWindows::TryCreateVideoDecoderTransform(MFVideoFormat_HEVC));
			break;
		}
		case EDecoderTransformType::AAC:
		{
			bTransformAvailable = SUCCEEDED(PlatformElectraDecodersWindows::TryCreateAACDecoderTransform());
			break;
		}
		default:
		{
			break;
		}
	}
	if (bCOMInitialized)
	{
		FPlatformMisc::CoUninitialize();
	}

	PlatformElectraDecodersWindows::DecoderTransformAvailable.Emplace(InDecoderTransformType, bTransformAvailable);
	return bTransformAvailable;
#else
	return false;
#endif
}
