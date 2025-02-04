// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"

#include "Discovery/DiscoveryRequester.h"

class LIVELINKHUBDISCOVERY_API FLiveLinkHubDiscovery : public IModuleInterface
{
public:

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	TSharedRef<UE::CaptureManager::FDiscoveryRequester> GetDiscoveryRequster();

private:

	TSharedPtr<UE::CaptureManager::FDiscoveryRequester> DiscoveryRequester;
};
