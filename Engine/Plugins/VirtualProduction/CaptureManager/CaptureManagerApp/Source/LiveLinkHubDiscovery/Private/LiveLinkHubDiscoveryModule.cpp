// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkHubDiscoveryModule.h"

void FLiveLinkHubDiscovery::StartupModule()
{
	DiscoveryRequester = MakeShared<UE::CaptureManager::FDiscoveryRequester>();
}

void FLiveLinkHubDiscovery::ShutdownModule()
{
	DiscoveryRequester = nullptr;
}

TSharedRef<UE::CaptureManager::FDiscoveryRequester> FLiveLinkHubDiscovery::GetDiscoveryRequster()
{
	return DiscoveryRequester.ToSharedRef();
}

IMPLEMENT_MODULE(FLiveLinkHubDiscovery, LiveLinkHubDiscovery);