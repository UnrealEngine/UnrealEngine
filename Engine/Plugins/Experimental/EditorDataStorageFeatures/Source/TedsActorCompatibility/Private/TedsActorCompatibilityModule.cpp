// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsActorCompatibilityModule.h"

#include "Modules/ModuleManager.h"

namespace UE::Editor::DataStorage
{
	void FTedsActorCompatibilityModule::StartupModule()
	{
		IModuleInterface::StartupModule();

		FModuleManager::Get().LoadModule(TEXT("TypedElementFramework"));
	}

	void FTedsActorCompatibilityModule::ShutdownModule()
	{
		IModuleInterface::ShutdownModule();
	}
} // namespace UE::Editor::DataStorage

IMPLEMENT_MODULE(UE::Editor::DataStorage::FTedsActorCompatibilityModule, TedsActorCompatibility);