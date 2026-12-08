// Copyright Epic Games, Inc. All Rights Reserved.

#include "WasmPlatformApplicationMisc.h"
#include "WasmApplication.h"
#include "Modules/ModuleManager.h"

void FWasmPlatformApplicationMisc::PostInit()
{
//	FModuleManager::Get().LoadModule("MapPakDownloader");
}

GenericApplication* FWasmPlatformApplicationMisc::CreateApplication()
{
	return FWasmApplication::CreateWasmApplication();
}
