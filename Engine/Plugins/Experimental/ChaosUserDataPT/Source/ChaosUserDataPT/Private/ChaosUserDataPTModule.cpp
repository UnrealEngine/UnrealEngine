// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosUserDataPTModule.h"
#include "ChaosUserDataPT.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"

namespace Chaos
{
	CHAOSUSERDATAPT_API bool bSkipNullPayloadOnAdd = true;
	static FAutoConsoleVariableRef CVarSkipNullPayloadOnAdd(
		TEXT("p.Chaos.UserDataPT.SkipNullPayloadOnAdd"),
		bSkipNullPayloadOnAdd,
		TEXT("Skip null or invalid user data instead of storing it over the existing entry."));

	CHAOSUSERDATAPT_API bool bSkipInputsDuringResim = true;
	static FAutoConsoleVariableRef CVarSkipInputsDuringResim(
		TEXT("p.Chaos.UserDataPT.SkipInputsDuringResim"),
		bSkipInputsDuringResim,
		TEXT("Do not apply user data inputs replayed by a resimulation. They were applied when first consumed, and their payloads have been moved out."));
}

void FChaosUserDataPTModule::StartupModule()
{
	// This code will execute after your module is loaded into memory; the exact timing is specified in the .uplugin file per-module
}

void FChaosUserDataPTModule::ShutdownModule()
{
	// This function may be called during shutdown to clean up your module.  For modules that support dynamic reloading,
	// we call this function before unloading the module.
}

IMPLEMENT_MODULE(FChaosUserDataPTModule, ChaosUserDataPT)
