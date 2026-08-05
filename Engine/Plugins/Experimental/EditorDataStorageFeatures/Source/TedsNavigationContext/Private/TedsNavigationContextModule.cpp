// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsNavigationContextModule.h"

#include "Modules/ModuleManager.h"

#include "DataStorage/Features.h"
#include "TedsNavigationContextStyle.h"

namespace UE::Editor::DataStorage::NavigationContext
{
	void FTedsNavigationContextModule::StartupModule()
	{
		FModuleManager::Get().LoadModule(TEXT("TypedElementFramework"));

		FTedsNavigationContextStyle::Initialize();
	}

	void FTedsNavigationContextModule::ShutdownModule()
	{
		FTedsNavigationContextStyle::Shutdown();

		IModuleInterface::ShutdownModule();
	}

	FTedsNavigationContextModule* FTedsNavigationContextModule::Get()
	{
		return FModuleManager::Get().LoadModulePtr<FTedsNavigationContextModule>(TEXT("TedsNavigationContext"));
	}

	FTedsNavigationContextModule& FTedsNavigationContextModule::GetChecked()
	{
		return FModuleManager::Get().LoadModuleChecked<FTedsNavigationContextModule>(TEXT("TedsNavigationContext"));
	}
} // namespace UE::Editor::DataStorage::NavigationContext

IMPLEMENT_MODULE(UE::Editor::DataStorage::NavigationContext::FTedsNavigationContextModule, TedsNavigationContext);
