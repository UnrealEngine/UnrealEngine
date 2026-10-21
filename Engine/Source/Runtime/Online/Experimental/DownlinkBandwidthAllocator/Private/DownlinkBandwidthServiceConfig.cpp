// Copyright Epic Games, Inc. All Rights Reserved.
#include "DownlinkBandwidthServiceConfig.h"

namespace BAConfig
{
	UE::BandwidthAllocatorInterface::EBandwidthPriority StringToLex(FString& EnumString)
	{
		if (EnumString.Contains(TEXT("High")))
		{
			return UE::BandwidthAllocatorInterface::EBandwidthPriority::HighPriority;
		}
		else if (EnumString.Contains(TEXT("Medium")))
		{
			return UE::BandwidthAllocatorInterface::EBandwidthPriority::MediumPriority;
		}
		else if (EnumString.Contains(TEXT("Low")))
		{
			return UE::BandwidthAllocatorInterface::EBandwidthPriority::LowPriority;
		}
		else
		{
			return UE::BandwidthAllocatorInterface::EBandwidthPriority::WhenAvailable;
		}
	};
	
	UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData ConvertConfigServiceDataToAllocatorServiceData(FBandwidthServiceInitialConfigData& ConfigData)
	{
		UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData ServiceData;
		ServiceData.ServiceName = ConfigData.ServiceName;
		ServiceData.bActiveConnection = ConfigData.bActiveConnection;
		ServiceData.BandwidthThrottleLimitInKbps = ConfigData.BandwidthThrottleLimitInKbps;
		ServiceData.GuaranteedBandwidthInKbps = ConfigData.GuaranteedBandwidthInKbps;
		ServiceData.IdleGameplayPriority = StringToLex(ConfigData.IdlePriorityString);
		ServiceData.InGameplayPriority = StringToLex(ConfigData.GameplayPriorityString);
		return ServiceData;
	}
}

void UDownlinkBandwidthServiceConfig::PostReloadConfig(class FProperty* PropertyThatWasLoaded)
{
	Super::PostReloadConfig(PropertyThatWasLoaded);
	UpdateInterface();

	if (FDownlinkBandwidthAllocatorInterface* BAInterface = FDownlinkBandwidthAllocatorInterface::GetInterface())
	{
		BAInterface->PerformAllocatorSignupFromQueue();
	}
};

void UDownlinkBandwidthServiceConfig::UpdateInterface()
{
	FDownlinkBandwidthAllocatorInterface* BAInterface = FDownlinkBandwidthAllocatorInterface::GetInterface();
	if (!BAInterface)
	{
		// Interface hasn't finished registration: 
		// This means the susbsystem will not have initialized as well and 
		// thus we can early out here and let the subsystem initialization call this when the interface exists
		return;
	}

	for (FBandwidthServiceInitialConfigData& ConfigData : ConfiguredServices)
	{
		UE::BandwidthAllocatorInterface::FBandwidthServiceInitialData ServiceData = BAConfig::ConvertConfigServiceDataToAllocatorServiceData(ConfigData);
		BAInterface->AddToSignupQueueFromConfig(ServiceData);
	}
};
