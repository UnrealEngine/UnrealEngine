// Copyright Epic Games, Inc. All Rights Reserved.

#include "RHI.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"

FDynamicRHI* PlatformCreateDynamicRHI()
{
	IDynamicRHIModule& DynamicRHIModule = FModuleManager::LoadModuleChecked<IDynamicRHIModule>(TEXT("WebRHI"));
	return DynamicRHIModule.CreateRHI();
}
