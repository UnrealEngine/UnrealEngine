// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsFeatureOrchestratorModule.h"

#include "Modules/ModuleManager.h"
#include "TedsFeatureOrchestratorMenusPrivate.h"

namespace UE::Editor::DataStorage::FeatureOrchestrator
{


void FTedsFeatureOrchestratorModule::StartupModule()
{
	FModuleManager::Get().LoadModule(TEXT("TypedElementFramework"));
}

void FTedsFeatureOrchestratorModule::ShutdownModule()
{
	StopPresentingMenuContributions();
	IModuleInterface::ShutdownModule();
}

FTedsFeatureOrchestratorModule& FTedsFeatureOrchestratorModule::Get()
{
	return FModuleManager::Get().LoadModuleChecked<FTedsFeatureOrchestratorModule>(TEXT("TedsFeatureOrchestrator"));
}

} // namespace UE::Editor::DataStorage::FeatureOrchestrator

IMPLEMENT_MODULE(UE::Editor::DataStorage::FeatureOrchestrator::FTedsFeatureOrchestratorModule, TedsFeatureOrchestrator);
