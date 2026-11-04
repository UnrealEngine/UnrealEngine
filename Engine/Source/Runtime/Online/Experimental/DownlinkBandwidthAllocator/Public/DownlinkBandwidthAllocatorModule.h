// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Features/IModularFeatures.h"
#include "Modules/ModuleManager.h"


class FDownlinkBandwidthAllocatorInterface;


// DownlinkBandwidthAllocator module
// Hosts an engine-scoped owner of downlink bandwidth allocation policy.
// All lifecycle work is operated through UDownlinkBandwidthAllocatorSubsystem,
// so the module itself needs no startup behaviour.
class FDownlinkBandwidthAllocatorModule : public IModuleInterface
{
	void StartupModule() override;

	void ShutdownModule() override;

private:
	IModuleInterface* ManagerModulePointer = nullptr;
	TSharedPtr<FDownlinkBandwidthAllocatorInterface> InterfacePointer;
};