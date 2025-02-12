// Copyright Epic Games, Inc. All Rights Reserved.

#include "PixelStreaming2Module.h"

#include "Blueprints/PixelStreaming2InputComponent.h"
#include "Engine/Engine.h"
#include "IPixelStreaming2Streamer.h"
#include "Logging.h"
#include "PixelStreaming2Delegates.h"
#include "PixelStreaming2PluginSettings.h"
#include "RHI.h"
#include "Thread.h"
#include "UtilsCoder.h"
#include "UtilsCore.h"
#include "VideoProducer.h"
#include "Video/Encoders/Configs/VideoEncoderConfigAV1.h"
#include "Video/Encoders/Configs/VideoEncoderConfigH264.h"

namespace UE::PixelStreaming2
{
	FPixelStreaming2Module* FPixelStreaming2Module::PixelStreaming2Module = nullptr;

	FPixelStreaming2Module* FPixelStreaming2Module::GetModule()
	{
		if (!PixelStreaming2Module)
		{
			PixelStreaming2Module = FModuleManager::Get().LoadModulePtr<FPixelStreaming2Module>("PixelStreaming2");
		}

		return PixelStreaming2Module;
	}

	void FPixelStreaming2Module::StartupModule()
	{
		if (!IsStreamingSupported())
		{
			return;
		}

		if (!FSlateApplication::IsInitialized())
		{
			return;
		}

		const ERHIInterfaceType RHIType = GDynamicRHI ? RHIGetInterfaceType() : ERHIInterfaceType::Hidden;
		// only D3D11/D3D12/Vulkan is supported
		if (!(RHIType == ERHIInterfaceType::D3D11 || RHIType == ERHIInterfaceType::D3D12 || RHIType == ERHIInterfaceType::Vulkan || RHIType == ERHIInterfaceType::Metal))
		{
#if !WITH_DEV_AUTOMATION_TESTS
			UE_LOG(LogPixelStreaming2, Warning, TEXT("Only D3D11/D3D12/Vulkan/Metal Dynamic RHI is supported. Detected %s"), GDynamicRHI != nullptr ? GDynamicRHI->GetName() : TEXT("[null]"));
#endif
			return;
		}

		// Initialize PixelStreaming thread. Handles tasks like audio pushing and conference ticking
		PixelStreamingThread = MakeShared<FPixelStreamingThread>();

		// Extra Initialisations post loading console commands
		IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("PixelStreaming.StartStreaming"),
			TEXT("Start all streaming sessions"),
			FConsoleCommandDelegate::CreateLambda([DefaultStreamer = this->DefaultStreamer]() {
				if (DefaultStreamer)
				{
					DefaultStreamer->StartStreaming();
				}
			}));
		IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("PixelStreaming.StopStreaming"),
			TEXT("End any existing streaming sessions."),
			FConsoleCommandDelegate::CreateLambda([DefaultStreamer = this->DefaultStreamer]() {
				if (DefaultStreamer)
				{
					DefaultStreamer->StopStreaming();
				}
			}));

		FCoreDelegates::OnAllModuleLoadingPhasesComplete.AddLambda([this]() {
			if (!IsPlatformSupported())
			{
				return;
			}

			if (!ensure(GEngine != nullptr))
			{
				return;
			}

			const EVideoCodec SelectedCodec = UE::PixelStreaming2::GetEnumFromCVar<EVideoCodec>(UPixelStreaming2PluginSettings::CVarEncoderCodec);
			if ((SelectedCodec == EVideoCodec::H264 && !IsHardwareEncoderSupported<FVideoEncoderConfigH264>())
				|| (SelectedCodec == EVideoCodec::AV1 && !IsHardwareEncoderSupported<FVideoEncoderConfigAV1>()))
			{
				UE_LOG(LogPixelStreaming2, Warning, TEXT("Could not setup hardware encoder. This is usually a driver issue or hardware limitation, try reinstalling your drivers."));
				UE_LOG(LogPixelStreaming2, Warning, TEXT("Falling back to VP8 software video encoding."));
				UPixelStreaming2PluginSettings::CVarEncoderCodec.AsVariable()->SetWithCurrentPriority(*UE::PixelStreaming2::GetCVarStringFromEnum(EVideoCodec::VP8));
				if (UPixelStreaming2Delegates* Delegates = UPixelStreaming2Delegates::Get())
				{
					Delegates->OnFallbackToSoftwareEncoding.Broadcast();
					Delegates->OnFallbackToSoftwareEncodingNative.Broadcast();
				}
			}

			FApp::SetUnfocusedVolumeMultiplier(1.0f);

			// HACK (Eden.Harris): Until or if we ever find a workaround for fencing, we need to ensure capture always uses a fence.
			// If we don't then we get frequent and intermittent stuttering as textures are rendered to while being encoded.
			// From testing NVENC + CUDA pathway seems acceptable without a fence in most cases so we use the faster, unsafer path there.
			if (IsRHIDeviceAMD())
			{
				if (!UPixelStreaming2PluginSettings::CVarCaptureUseFence.GetValueOnAnyThread())
				{
					UE_LOGFMT(LogPixelStreaming2, Warning, "AMD GPU Device detected, setting PixelStreaming2.CaptureUseFence to true to avoid screen tearing in stream.");
				}

				UPixelStreaming2PluginSettings::CVarCaptureUseFence.AsVariable()->Set(true);
			}

			bModuleReady = true;
			ReadyEvent.Broadcast(*this);

			// This is called after the ready event is broadcast so that other modules have a chance to initialize
			// themselves before streamer creation
			if (!GIsEditor)
			{
				// We don't want to create the default streamer when using the editor
				InitDefaultStreamer();

				// The user has specified a URL on the command line or ini meaning their intention is to start streaming immediately
				if (!DefaultStreamer->GetConnectionURL().IsEmpty())
				{
					DefaultStreamer->StartStreaming();
				}
			}
		});
	}

	void FPixelStreaming2Module::ShutdownModule()
	{
		if (!IsStreamingSupported())
		{
			return;
		}

		// We explicitly call release on streamer so WebRTC gets shutdown before our module is deleted
		// additionally the streamer does a bunch of delegate calls and unbinds which seem to have issues
		// when called during engine destruction rather than here.
		DefaultStreamer.Reset();

		Streamers.Empty();

		// Reset thread must be called before tasks to ensure it does not attempt to run any partially destroyed tasks from the AudioMixingCapturer
		PixelStreamingThread.Reset();
	}

	IPixelStreaming2Module::FReadyEvent& FPixelStreaming2Module::OnReady()
	{
		return ReadyEvent;
	}

	bool FPixelStreaming2Module::IsReady()
	{
		return bModuleReady;
	}

	bool FPixelStreaming2Module::StartStreaming()
	{
		bool bStreamingStarted = false;
		Streamers.Apply([&bStreamingStarted](FString StreamerId, TWeakPtr<IPixelStreaming2Streamer> WeakStreamer) {
			if (TSharedPtr<IPixelStreaming2Streamer> PinnedStreamer = WeakStreamer.Pin())
			{
				PinnedStreamer->StartStreaming();
				bStreamingStarted = true;
			}
		});

		return bStreamingStarted;
	}

	void FPixelStreaming2Module::StopStreaming()
	{
		Streamers.Apply([](FString StreamerId, TWeakPtr<IPixelStreaming2Streamer> WeakStreamer) {
			if (TSharedPtr<IPixelStreaming2Streamer> PinnedStreamer = WeakStreamer.Pin())
			{
				PinnedStreamer->StopStreaming();
			}
		});
	}

	TSharedPtr<IPixelStreaming2Streamer> FPixelStreaming2Module::CreateStreamer(const FString& StreamerId, const FString& Type)
	{
		TSharedPtr<IPixelStreaming2Streamer> ExistingStreamer = FindStreamer(StreamerId);
		if (ExistingStreamer)
		{
			return ExistingStreamer;
		}

		IPixelStreaming2StreamerFactory*	 Factory = IPixelStreaming2StreamerFactory::Get(Type);
		TSharedPtr<IPixelStreaming2Streamer> NewStreamer = Factory->CreateNewStreamer(StreamerId);
		NewStreamer->Initialize();
		// Any time we create a new streamer, populate it's signalling server URL with whatever is in the ini, console or command line
		NewStreamer->SetConnectionURL(UPixelStreaming2PluginSettings::CVarConnectionURL.GetValueOnAnyThread());

		RegisterCustomHandlers(NewStreamer);

		Streamers.Add(StreamerId, NewStreamer);

		return NewStreamer;
	}

	TSharedPtr<IPixelStreaming2VideoProducer> FPixelStreaming2Module::CreateVideoProducer()
	{
		return FVideoProducer::Create();
	}

	TSharedPtr<IPixelStreaming2AudioProducer> FPixelStreaming2Module::CreateAudioProducer()
	{
		// TODO (william.belcher): This will be fixed with the refactor to audio mixing.
		return nullptr;
	}

	TArray<FString> FPixelStreaming2Module::GetStreamerIds()
	{
		TSet<FString> KeySet;
		{
			Streamers.GetKeys(KeySet);
		}

		TArray<FString> KeyArray;
		for (const FString& Key : KeySet)
		{
			KeyArray.Add(Key);
		}
		return KeyArray;
	}

	TSharedPtr<IPixelStreaming2Streamer> FPixelStreaming2Module::FindStreamer(const FString& StreamerId)
	{
		if (Streamers.Contains(StreamerId))
		{
			return Streamers[StreamerId].Pin();
		}
		return nullptr;
	}

	TSharedPtr<IPixelStreaming2Streamer> FPixelStreaming2Module::DeleteStreamer(const FString& StreamerId)
	{
		TSharedPtr<IPixelStreaming2Streamer> ToBeDeleted;
		if (Streamers.Contains(StreamerId))
		{
			ToBeDeleted = Streamers[StreamerId].Pin();
			Streamers.Remove(StreamerId);
		}
		return ToBeDeleted;
	}

	void FPixelStreaming2Module::DeleteStreamer(TSharedPtr<IPixelStreaming2Streamer> ToBeDeleted)
	{
		FString StreamerIdToRemove;
		Streamers.ApplyUntil([&StreamerIdToRemove, &ToBeDeleted](FString StreamerId, TWeakPtr<IPixelStreaming2Streamer> WeakStreamer) {
			if (WeakStreamer.Pin() == ToBeDeleted)
			{
				StreamerIdToRemove = StreamerId;
				return true;
			}
			return false;
		});
		if (!StreamerIdToRemove.IsEmpty())
		{
			Streamers.Remove(StreamerIdToRemove);
		}
	}

	FString FPixelStreaming2Module::GetDefaultStreamerID()
	{
		return UPixelStreaming2PluginSettings::CVarDefaultStreamerID.GetValueOnAnyThread();
	}

	FString FPixelStreaming2Module::GetDefaultConnectionURL()
	{
		return UPixelStreaming2PluginSettings::CVarConnectionURL.GetValueOnAnyThread();
	}

	void FPixelStreaming2Module::ForEachStreamer(const TFunction<void(TSharedPtr<IPixelStreaming2Streamer>)>& Func)
	{
		TSet<FString> KeySet;
		Streamers.GetKeys(KeySet);

		for (auto&& StreamerId : KeySet)
		{
			if (TSharedPtr<IPixelStreaming2Streamer> Streamer = FindStreamer(StreamerId))
			{
				Func(Streamer);
			}
		}
	}

	void FPixelStreaming2Module::AddInputComponent(UPixelStreaming2Input* InInputComponent)
	{
		InputComponents.Add(InInputComponent);
	}

	void FPixelStreaming2Module::RemoveInputComponent(UPixelStreaming2Input* InInputComponent)
	{
		InputComponents.Remove(InInputComponent);
	}

	const TArray<UPixelStreaming2Input*> FPixelStreaming2Module::GetInputComponents()
	{
		return InputComponents;
	}

	void FPixelStreaming2Module::RegisterCustomHandlers(TSharedPtr<IPixelStreaming2Streamer> Streamer)
	{
		if (TSharedPtr<IPixelStreaming2InputHandler> InputHandler = Streamer->GetInputHandler().Pin())
		{
			// Set Encoder.MinQP Legacy CVar
			InputHandler->SetCommandHandler(TEXT("Encoder.MinQP"), [](FString PlayerId, FString Descriptor, FString MinQPString) {
				int MinQP = FCString::Atoi(*MinQPString);
				UPixelStreaming2PluginSettings::CVarEncoderMaxQuality->SetWithCurrentPriority(FMath::RoundToFloat(100.0f * (1.0f - (FMath::Clamp<int32>(MinQP, 0, 51) / 51.0f))));
			});

			// Set Encoder.MaxQP Legacy CVar
			InputHandler->SetCommandHandler(TEXT("Encoder.MaxQP"), [](FString PlayerId, FString Descriptor, FString MaxQPString) {
				int MaxQP = FCString::Atoi(*MaxQPString);
				UPixelStreaming2PluginSettings::CVarEncoderMinQuality->SetWithCurrentPriority(FMath::RoundToFloat(100.0f * (1.0f - (FMath::Clamp<int32>(MaxQP, 0, 51) / 51.0f))));
			});

			// Set Encoder.MinQuality CVar
			InputHandler->SetCommandHandler(TEXT("Encoder.MinQuality"), [](FString PlayerId, FString Descriptor, FString MinQualityString) {
				int MinQuality = FCString::Atoi(*MinQualityString);
				UPixelStreaming2PluginSettings::CVarEncoderMinQuality->SetWithCurrentPriority(FMath::Clamp<int32>(MinQuality, 0, 100));
			});

			// Set Encoder.MaxQuality CVar
			InputHandler->SetCommandHandler(TEXT("Encoder.MaxQuality"), [](FString PlayerId, FString Descriptor, FString MaxQualityString) {
				int MaxQuality = FCString::Atoi(*MaxQualityString);
				UPixelStreaming2PluginSettings::CVarEncoderMaxQuality->SetWithCurrentPriority(FMath::Clamp<int32>(MaxQuality, 0, 100));
			});

			// Set WebRTC max FPS
			InputHandler->SetCommandHandler(TEXT("WebRTC.Fps"), [](FString PlayerId, FString Descriptor, FString FPSString) {
				int FPS = FCString::Atoi(*FPSString);
				UPixelStreaming2PluginSettings::CVarWebRTCFps->SetWithCurrentPriority(FPS);
			});

			// Set MinBitrate
			InputHandler->SetCommandHandler(TEXT("WebRTC.MinBitrate"), [InputHandler](FString PlayerId, FString Descriptor, FString MinBitrateString) {
				if (InputHandler->IsElevated(PlayerId))
				{
					int MinBitrate = FCString::Atoi(*MinBitrateString);
					UPixelStreaming2PluginSettings::CVarWebRTCMinBitrate->SetWithCurrentPriority(MinBitrate);
				}
			});

			// Set MaxBitrate
			InputHandler->SetCommandHandler(TEXT("WebRTC.MaxBitrate"), [InputHandler](FString PlayerId, FString Descriptor, FString MaxBitrateString) {
				if (InputHandler->IsElevated(PlayerId))
				{
					int MaxBitrate = FCString::Atoi(*MaxBitrateString);
					UPixelStreaming2PluginSettings::CVarWebRTCMaxBitrate->SetWithCurrentPriority(MaxBitrate);
				}
			});

			InputHandler->RegisterMessageHandler(EPixelStreaming2ToStreamerMessage::UIInteraction, [this](FString PlayerId, FMemoryReader Ar) { HandleUIInteraction(Ar); });

			// Handle special cases when the InputHandler itself wants to send a message out to all the peers.
			// Some special cases include when virtual gamepads are connected and a controller id needs to be transmitted.
			TWeakPtr<IPixelStreaming2Streamer> WeakStreamer = Streamer;
			InputHandler->OnSendMessage.AddLambda([WeakStreamer](FString MessageName, FMemoryReader Ar) {
				TSharedPtr<IPixelStreaming2Streamer> Streamer = WeakStreamer.Pin();
				if (!Streamer)
				{
					return;
				}
				FString Descriptor;
				Ar << Descriptor;
				Streamer->SendAllPlayersMessage(MessageName, Descriptor);
			});
		}
	}

	void FPixelStreaming2Module::HandleUIInteraction(FMemoryReader Ar)
	{
		FString Res;
		Res.GetCharArray().SetNumUninitialized(Ar.TotalSize() / 2 + 1);
		Ar.Serialize(Res.GetCharArray().GetData(), Ar.TotalSize());

		FString Descriptor = Res.Mid(1);

		UE_LOG(LogPixelStreaming2, Verbose, TEXT("UIInteraction: %s"), *Descriptor);
		for (UPixelStreaming2Input* InputComponent : InputComponents)
		{
			InputComponent->OnInputEvent.Broadcast(Descriptor);
		}
	}

	void FPixelStreaming2Module::InitDefaultStreamer()
	{
		UE_LOGFMT(LogPixelStreaming2, Log, "Initializing default streamer. ID: [{0}], Type: [{1}]", GetDefaultStreamerID(), UPixelStreaming2PluginSettings::CVarDefaultStreamerType.GetValueOnAnyThread());
		DefaultStreamer = CreateStreamer(GetDefaultStreamerID(), UPixelStreaming2PluginSettings::CVarDefaultStreamerType.GetValueOnAnyThread());
	}
} // namespace UE::PixelStreaming2

IMPLEMENT_MODULE(UE::PixelStreaming2::FPixelStreaming2Module, PixelStreaming2)
