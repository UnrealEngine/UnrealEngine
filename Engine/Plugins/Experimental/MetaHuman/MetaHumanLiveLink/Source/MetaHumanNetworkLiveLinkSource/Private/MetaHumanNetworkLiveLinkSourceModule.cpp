// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanNetworkLiveLinkSourceModule.h"
#include "Misc/CoreDelegates.h"

IMPLEMENT_MODULE(FMetaHumanNetworkLiveLinkSourceModule, MetaHumanNetworkLiveLinkSource);

void FMetaHumanNetworkLiveLinkSourceModule::ShutdownModule()
{
	IModuleInterface::ShutdownModule();
}

void FMetaHumanNetworkLiveLinkSourceModule::StartupModule()
{
	IModuleInterface::StartupModule();
	
	FCoreDelegates::OnPostEngineInit.AddLambda([this]()
		{
			Discovery = MakeShared<FMetaHumanNetworkDiscovery>();
			Discovery->Start();
		});
	FCoreDelegates::OnEnginePreExit.AddLambda([this]()
		{
			Discovery->Stop();
		});
}

TSharedRef<FMetaHumanNetworkDiscovery> FMetaHumanNetworkLiveLinkSourceModule::GetDiscovery()
{
	return Discovery.ToSharedRef();
}
