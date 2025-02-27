// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeOpenUSDImportModule.h"

#include "Engine/Engine.h"
#include "InterchangeManager.h"
#include "InterchangeUsdTranslator.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"

void FInterchangeOpenUSDImportModule::StartupModule()
{
	using namespace UE::Interchange;
	auto RegisterItems = []()
	{
		UInterchangeManager& InterchangeManager = UInterchangeManager::GetInterchangeManager();
		InterchangeManager.RegisterTranslator(UInterchangeUSDTranslator::StaticClass());
	};
	if (GEngine)
	{
		RegisterItems();
	}
	else
	{
		FCoreDelegates::OnPostEngineInit.AddLambda(RegisterItems);
	}
}
void FInterchangeOpenUSDImportModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FInterchangeOpenUSDImportModule, InterchangeOpenUSDImport)