// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

namespace UE::Editor::DataStorage::NavigationContext
{
	class FTedsNavigationContextModule : public IModuleInterface
	{
	public:
		virtual void StartupModule() override;
		virtual void ShutdownModule() override;

		TEDSNAVIGATIONCONTEXT_API static FTedsNavigationContextModule* Get();
		TEDSNAVIGATIONCONTEXT_API static FTedsNavigationContextModule& GetChecked();
	};
} // namespace UE::Editor::DataStorage::NavigationContext
