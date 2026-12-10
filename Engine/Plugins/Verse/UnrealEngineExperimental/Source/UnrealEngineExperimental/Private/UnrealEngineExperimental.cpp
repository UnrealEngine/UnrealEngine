// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UnrealEngineExperimental.h"

#include "IVersePrintModule.h"
#include "Modules/ModuleManager.h"
#include "Diagnostics/DiagnosticsLog.h"

#define LOCTEXT_NAMESPACE "FUnrealEngineExperimentalModule"

void FUnrealEngineExperimentalModule::StartupModule()
{
	DiagnosticUtils::CachePrintStringDefaultDuration();

	// Register print handling with verse module
	if (IVersePrintModule* VerseModule = FModuleManager::GetModulePtr<IVersePrintModule>("VersePrint"))
	{
		VerseModule->RegisterPrintHandler(this);
		bRegisteredPrintHandler = true;
	}
	else
	{
		FModuleManager::Get().OnModulesChanged().AddRaw(this, &FUnrealEngineExperimentalModule::OnModuleChanged);
	}
}

void FUnrealEngineExperimentalModule::ShutdownModule()
{
	// Unregister print handling with the verse module
	if (bRegisteredPrintHandler)
	{ 
		if (IVersePrintModule* VerseModule = FModuleManager::GetModulePtr<IVersePrintModule>("VersePrint"))
		{
			VerseModule->UnregisterPrintHandler(this);
		}
	}
	FModuleManager::Get().OnModulesChanged().RemoveAll(this);
}

void FUnrealEngineExperimentalModule::Print(verse::string const& Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color)
{
	DiagnosticUtils::Print(Message, Duration, Color);
}

void FUnrealEngineExperimentalModule::Print(TNonNullPtr<verse::message> Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color, const UObject* WorldContext)
{
	DiagnosticUtils::Print(Message, Duration, Color, WorldContext);
}

void FUnrealEngineExperimentalModule::OnModuleChanged(FName ModuleName, EModuleChangeReason ChangeReason)
{
	if (!bRegisteredPrintHandler && ModuleName == FName("VersePrint") && ChangeReason == EModuleChangeReason::ModuleLoaded)
	{ 
		if (IVersePrintModule* VerseModule = FModuleManager::GetModulePtr<IVersePrintModule>("VersePrint"))
		{
			VerseModule->RegisterPrintHandler(this);
			bRegisteredPrintHandler = true;
		}
	}
}

#undef LOCTEXT_NAMESPACE
	
IMPLEMENT_MODULE(FUnrealEngineExperimentalModule, UnrealEngineExperimental)