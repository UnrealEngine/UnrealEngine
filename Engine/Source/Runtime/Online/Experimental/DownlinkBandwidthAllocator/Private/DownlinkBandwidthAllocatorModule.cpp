// Copyright Epic Games, Inc. All Rights Reserved.
#include "DownlinkBandwidthAllocatorModule.h"
#include "DownlinkBandwidthAllocatorInterface.h"

void FDownlinkBandwidthAllocatorModule::StartupModule()
{
	// May be needed for migration if load removed from LaunchEngineLoop
	if (!ManagerModulePointer)
	{
		ManagerModulePointer = FModuleManager::Get().LoadModule("DownlinkBandwidthManager");
	}

	// Will create Singleton if it doesn't exist and registers
	if (!InterfacePointer.IsValid())
	{
		InterfacePointer = MakeShared<FDownlinkBandwidthAllocatorInterface>();
		IModularFeatures::Get().RegisterModularFeature(UE::BandwidthAllocatorInterface::BAModularFeatureInterfaceName, InterfacePointer.Get());
	}
}

void FDownlinkBandwidthAllocatorModule::ShutdownModule()
{
	if (InterfacePointer.IsValid())
	{
		InterfacePointer->ClearDelegatesForShutdown();
		IModularFeatures::Get().UnregisterModularFeature(UE::BandwidthAllocatorInterface::BAModularFeatureInterfaceName, InterfacePointer.Get());
		InterfacePointer.Reset();
	}

	if (ManagerModulePointer)
	{
		ManagerModulePointer = nullptr;
	}
}


IMPLEMENT_MODULE(FDownlinkBandwidthAllocatorModule, DownlinkBandwidthAllocator)
