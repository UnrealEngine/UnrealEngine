// Copyright Epic Games, Inc. All Rights Reserved.

#include "CaptureCommunicationManagerModule.h"

void FCaptureCommunicationManagerModule::StartupModule()
{
	CommunicationManager = MakeShared<FCommunicationManager>();
}

void FCaptureCommunicationManagerModule::ShutdownModule()
{
	CommunicationManager = nullptr;
}

TSharedRef<FCommunicationManager> FCaptureCommunicationManagerModule::GetManager()
{
	return CommunicationManager.ToSharedRef();
}

IMPLEMENT_MODULE(FCaptureCommunicationManagerModule, CaptureCommunicationManager);