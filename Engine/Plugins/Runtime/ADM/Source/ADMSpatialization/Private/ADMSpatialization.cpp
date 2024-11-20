// Copyright Epic Games, Inc. All Rights Reserved.

#include "ADMSpatialization.h"

#include "ADMDirectOutChannel.h"
#include "ADMSpatializationLog.h"
#include "ADMSpatializationModule.h"
#include "AudioMixerDevice.h"
#include "OSCClient.h"
#include "OSCMessage.h"
#include "OSCTypes.h"


void UADMEngineSubsystem::SetSendIPAddress(const FString& InIPAddress, int32 Port)
{
	using namespace UE::ADM::Spatialization;

	const FString EndpointStr = FString::Printf(TEXT("%s:%i"), *InIPAddress, Port);
	FIPv4Endpoint Endpoint;
	if (FIPv4Endpoint::Parse(EndpointStr, Endpoint))
	{
		FModule& Module = FModuleManager::Get().LoadModuleChecked<FModule>("ADMSpatialization");
		FADMSpatializationFactory& SpatFactory = Module.GetFactory();
		SpatFactory.SetSendIPEndpoint(Endpoint);
	}
	else
	{
		UE_LOG(LogADMSpatialization, Error, TEXT("Failed to parse specified ADM Spatialization client endpoint '%s'. Client IP not updated for ADM Spatialization."), *EndpointStr);
	}
}

namespace UE::ADM::Spatialization
{
	namespace SpatPrivate
	{
		FString SendEndpointCVar;
		FAutoConsoleVariableRef CVarOSCADMSendEndpoint(
			TEXT("au.ADM.Spatialization.OSCSendEndpoint"),
			SendEndpointCVar,
			TEXT("Override send (client) endpoint for ADM spatializer messaging (in the form 127.0.0.1:8000).")
			TEXT("Default: Empty (Does not override project setting)"),
			ECVF_Default);

		int32 PositionAddressOffsetCVar = 0;
		FAutoConsoleVariableRef CVarOSCADMPositionAddressOffset(
			TEXT("au.ADM.Spatialization.OSCPositionAddressOffset"),
			SendEndpointCVar,
			TEXT("Applies an index offset to all source Ids translated to OSC position source addresses.")
			TEXT("Default: 0 (No offset)"),
			ECVF_Default);

		static const FString SystemName(TEXT("ADM Spatialization"));

	} // namespace SpatPrivate

	FADMClient::FADMClient(const FIPv4Endpoint& InEndpoint)
	{
		FIPv4Endpoint IPEndpoint = InEndpoint;
		if (!SpatPrivate::SendEndpointCVar.IsEmpty())
		{
			FIPv4Endpoint::Parse(SpatPrivate::SendEndpointCVar, IPEndpoint);
		}

		ClientProxy = UE::OSC::IClientProxy::Create(SpatPrivate::SystemName);
		ClientProxy->SetSendIPEndpoint(IPEndpoint);
	}

	FOSCAddress FADMClient::CreateConfigAddress(int32 SourceId, FString InMethod)
	{
		TArray<FString> Containers
		{
			TEXT("adm"),
			TEXT("obj"),
			FString::FromInt(SourceId),
			TEXT("config")
		};

		FOSCAddress OSCAddress;
		OSCAddress.Set(MoveTemp(Containers), MoveTemp(InMethod));
		return OSCAddress;
	}

	FOSCAddress FADMClient::CreatePositionAddress(int32 SourceId, FString InMethod)
	{
		TArray<FString> Containers
		{
			TEXT("adm"),
			TEXT("obj"),
			FString::FromInt(SourceId + SpatPrivate::PositionAddressOffsetCVar)
		};

		FOSCAddress OSCAddress;
		OSCAddress.Set(MoveTemp(Containers), MoveTemp(InMethod));
		return OSCAddress;
	}

	void FADMClient::InitSource(int32 InSourceId, bool bCartesian)
	{
		using namespace UE::OSC;

		if (ClientProxy.IsValid())
		{
			FOSCAddress OSCAddress = CreateConfigAddress(InSourceId, TEXT("cartesian"));
			FOSCMessage Msg(MoveTemp(OSCAddress), { FOSCData((int32)(bCartesian)) });
			ClientProxy->SendMessage(Msg);
		}
	}

	void FADMClient::SetPosition(int32 InSourceId, const FVector& InPosition)
	{
		using namespace UE::OSC;

		if (ClientProxy.IsValid())
		{
			FOSCAddress OSCAddress = CreatePositionAddress(InSourceId, TEXT("xyz"));
			FOSCMessage Msg(MoveTemp(OSCAddress), { FOSCData((float)InPosition.X) , FOSCData((float)InPosition.Y), FOSCData((float)InPosition.Z) });
			ClientProxy->SendMessage(Msg);
		}
	}

	bool FADMClient::IsSet() const
	{
		return ClientProxy.IsValid();
	}

	FString FADMSpatializationFactory::GetDisplayName()
	{
		return SpatPrivate::SystemName;
	}

	bool FADMSpatializationFactory::SupportsPlatform(const FString& PlatformName)
	{
		return true;
	}

	TAudioSpatializationPtr FADMSpatializationFactory::CreateNewSpatializationPlugin(FAudioDevice* OwningDevice)
	{
		return MakeShared<FADMSpatialization>();
	}

	UClass* FADMSpatializationFactory::GetCustomSpatializationSettingsClass() const
	{
		return UADMSpatializationSourceSettings::StaticClass();
	};

	bool FADMSpatializationFactory::IsExternalSend()
	{
		return false;
	}

	int32 FADMSpatializationFactory::GetMaxSupportedChannels()
	{
		return 1;
	}

	void FADMSpatialization::Initialize(const FAudioPluginInitializationParams InitializationParams)
	{
		FModule& Module = FModuleManager::Get().LoadModuleChecked<FModule>("ADMSpatialization");
		FADMSpatializationFactory& SpatFactory = Module.GetFactory();
		const FIPv4Endpoint Endpoint = SpatFactory.GetSendIPEndpoint();

		SetClient(FADMClient(Endpoint));

		int32 NumDirectOutChannels = 0;
		Audio::FMixerDevice* AudioMixerDevice = static_cast<Audio::FMixerDevice*>(InitializationParams.AudioDevicePtr);
		if (!ensureMsgf(AudioMixerDevice, TEXT("Unable to initialize FADMSpatialization, null audio device")))
		{
			return;
		}

		Audio::IAudioMixerPlatformInterface* MixerPlatform = AudioMixerDevice->GetAudioMixerPlatform();
		if (!ensureMsgf(MixerPlatform, TEXT("Unable to initialize FADMSpatialization, null mixer platform")))
		{
			return;
		}

		NumBedChannels = AudioMixerDevice->GetNumDeviceChannels();
		NumDirectOutChannels = AudioMixerDevice->GetNumDirectOutChannels();
		
		NumSources = InitializationParams.NumSources;
		SampleRate = InitializationParams.SampleRate;

		checkf(NumSources >= 0 && NumSources <= AudioMixerDevice->GetMaxSources(), TEXT("NumSources is expected to be in the range of 0 to max sources for the mixer device"));
		checkf(SampleRate == AudioMixerDevice->GetSampleRate(), TEXT("SampleRate is expected to match the mixer device sample rate"));

		DirectOuts.Reset(InitializationParams.NumSources);
		for (uint32 Index = 0; Index < InitializationParams.NumSources; Index++)
		{
			DirectOuts.Emplace(Index, InitializationParams.BufferLength, MixerPlatform);
		}
	}

	void FADMSpatialization::Shutdown()
	{
		DirectOuts.Reset();
	}

	void FADMSpatialization::SetClient(FADMClient&& InClient)
	{
		Client = MoveTemp(InClient);
	}

	bool FADMSpatialization::IsSpatializationEffectInitialized() const
	{
		return true;
	}

	void FADMSpatialization::OnInitSource(const uint32 SourceId, const FName& AudioComponentUserId, const uint32 NumChannels, USpatializationPluginSourceSettingsBase* InSettings)
	{
		checkf((int32)SourceId < NumSources, TEXT("SourceId is expected to be less than the initialized max number of sources"));

		// Use SourceId as channel index
		DirectOuts[SourceId].SetIsActive(true);

		Client.InitSource((int32)(SourceId));
	}

	void FADMSpatialization::OnReleaseSource(const uint32 SourceId)
	{
		checkf((int32)SourceId < NumSources, TEXT("SourceId is expected to be less than the initialized max number of sources"));

		DirectOuts[SourceId].SetIsActive(false);
	}

	void FADMSpatialization::ProcessAudio(const FAudioPluginSourceInputData& InputData, FAudioPluginSourceOutputData& OutputData)
	{
		checkf(InputData.SourceId < NumSources, TEXT("SourceId is expected to be less than the initialized max number of sources"));

		DirectOuts[InputData.SourceId].ProcessDirectOut(InputData);
		Client.SetPosition(InputData.SourceId, InputData.SpatializationParams->EmitterPosition);
	}

	void FADMSpatialization::OnAllSourcesProcessed()
	{
		for (FSourceDirectOut& DirectOut : DirectOuts)
		{
			if (!DirectOut.GetIsActive())
			{
				// Send silience out non-active outputs to retain time alignment with other outputs
				DirectOut.ProcessSilience();
			}
		}
	}

} // namespace UE::ADMSpatialization
