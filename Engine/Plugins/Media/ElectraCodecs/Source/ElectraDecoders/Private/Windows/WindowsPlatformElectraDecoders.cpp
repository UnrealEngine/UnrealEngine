// Copyright Epic Games, Inc. All Rights Reserved.

#include "WindowsPlatformElectraDecoders.h"
#include "WindowsElectraDecodersPlatformResources.h"
#include "IElectraCodecRegistry.h"
#include "ElectraDecodersModule.h"

#include "h264/H264_VideoDecoder_Windows.h"
#include "h265/H265_VideoDecoder_Windows.h"
#include "aac/AAC_AudioDecoder_Windows.h"

#include "HAL/PlatformProcess.h"
#include "RHI.h"
#include "Async/Async.h"

#include "Microsoft/AllowMicrosoftPlatformTypes.h"
THIRD_PARTY_INCLUDES_START
#include "mftransform.h"
#include "mfapi.h"
#include "mferror.h"
#include "mfidl.h"
THIRD_PARTY_INCLUDES_END
#include "Microsoft/HideMicrosoftPlatformTypes.h"

DECLARE_CYCLE_STAT(TEXT("Electra decoder AsyncJob"), STAT_ElectraDecoderAsyncJob, STATGROUP_Media);


namespace PlatformElectraDecodersWindows
{
	static TArray<TSharedPtr<IElectraCodecFactory, ESPMode::ThreadSafe>> Factories;
	static bool bMFInitialized = false;

	static FCriticalSection AsyncJobAccessCS;
	static FGraphEventRef RunCodeAsyncEvent;
}


void FPlatformElectraDecodersWindows::Startup()
{
	// Minimum of Windows 8 required.
	if (!FPlatformMisc::VerifyWindowsVersion(6, 2))
	{
		UE_LOG(LogElectraDecoders, Error, TEXT("Need at least Windows 8.0."));
		return;
	}
	// We need RHI to perform conversion from the decoder output.
	if (GDynamicRHI == nullptr || RHIGetInterfaceType() == ERHIInterfaceType::Null)
	{
		UE_LOG(LogElectraDecoders, Log, TEXT("No or only dummy dynamic RHI detected, cannot use Electra decoders without RHI."));
		return;
	}

	// Prepare Microsoft's Media Foundation
	if (!(FPlatformProcess::GetDllHandle(TEXT("mf.dll"))
		&& FPlatformProcess::GetDllHandle(TEXT("mfplat.dll"))
		&& FPlatformProcess::GetDllHandle(TEXT("msmpeg2vdec.dll"))
		&& FPlatformProcess::GetDllHandle(TEXT("MSAudDecMFT.dll"))))
	{
		UE_LOG(LogElectraDecoders, Warning, TEXT("Could not load Media Foundation. One or more of these dlls not found - mf.dll, mfplat.dll, msmpeg2vdec.dll, MSAudDecMFT.dll. Usually this indicators running on a Windows Server OS."));
		return;
	}
	HRESULT Result = MFStartup(MF_VERSION);
	if (FAILED(Result))
	{
		UE_LOG(LogElectraDecoders, Error, TEXT("MFStartup failed with 0x%08x"), Result);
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
	if (InCodecFactoryToRegisterWith)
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


bool FElectraDecodersPlatformResourcesWindows::GetD3DDeviceAndVersion(void** OutD3DDevice, int32* OutD3DVersion)
{
	if (!GDynamicRHI || !OutD3DDevice || !OutD3DVersion)
	{
		return false;
	}
	auto RHIType = RHIGetInterfaceType();
	if (RHIType != ERHIInterfaceType::D3D11 && RHIType != ERHIInterfaceType::D3D12)
	{
		return false;
	}
	*OutD3DDevice = GDynamicRHI->RHIGetNativeDevice();
	*OutD3DVersion = RHIType == ERHIInterfaceType::D3D11 ? 11000 : 12000;
	return true;
}



class FElectraDecodersPlatformResourcesWindows::FAsyncConsecutiveTaskSync
{
public:
	FAsyncConsecutiveTaskSync() = default;
	~FAsyncConsecutiveTaskSync() = default;
	FGraphEventRef GraphEvent;
};

TSharedPtr<FElectraDecodersPlatformResourcesWindows::FAsyncConsecutiveTaskSync, ESPMode::ThreadSafe> FElectraDecodersPlatformResourcesWindows::CreateAsyncConsecutiveTaskSync()
{
	return MakeShared<FElectraDecodersPlatformResourcesWindows::FAsyncConsecutiveTaskSync, ESPMode::ThreadSafe>();
}

bool FElectraDecodersPlatformResourcesWindows::RunCodeAsync(TFunction<void()>&& InCodeToRun, TSharedPtr<FElectraDecodersPlatformResourcesWindows::FAsyncConsecutiveTaskSync, ESPMode::ThreadSafe> InTaskSync)
{
	FScopeLock Lock(&PlatformElectraDecodersWindows::AsyncJobAccessCS);

	// Execute code async
	// (We assume this to be code copying buffer data around. Hence we allow only ONE at any time to not clog up
	//  the buses even more and delay the copy process further)
	FGraphEventArray Events;
	auto& Event = InTaskSync ? InTaskSync->GraphEvent : PlatformElectraDecodersWindows::RunCodeAsyncEvent;
	if (Event.IsValid())
	{
		Events.Add(Event);
	}
	Event = FFunctionGraphTask::CreateAndDispatchWhenReady(MoveTemp(InCodeToRun), GET_STATID(STAT_ElectraDecoderAsyncJob), &Events);
	return true;
}
