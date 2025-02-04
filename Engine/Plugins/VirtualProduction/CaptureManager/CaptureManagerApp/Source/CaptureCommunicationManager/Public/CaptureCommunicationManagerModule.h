// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleManager.h"
#include "CaptureCommunicationManager.h"

class CAPTURECOMMUNICATIONMANAGER_API FCaptureCommunicationManagerModule 
	: public IModuleInterface
{
public:

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

	TSharedRef<FCommunicationManager> GetManager();

private:

	TSharedPtr<FCommunicationManager> CommunicationManager;

};
