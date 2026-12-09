// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
