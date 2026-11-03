// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "UObject/UObjectBase.h"
#include "WFToolset.h"
#include "WFToolsetLog.h"

DEFINE_LOG_CATEGORY(LogWidgetFinderToolset);

namespace UE::WidgetFinderToolset::Private
{
	/**
	 * Module loads at PostEngineInit (see the .uplugin), by which point the registry exists.
	 */
	class FWidgetFinderToolsetModule : public IModuleInterface
	{
	public:
		virtual void StartupModule() override
		{
			UToolsetRegistry::RegisterToolsetClass(UWidgetFinderToolset::StaticClass());
		}

		virtual void ShutdownModule() override
		{
			// On engine exit the UObject system may already be gone, making the call below unsafe.
			if (UObjectInitialized())
			{
				UToolsetRegistry::UnregisterToolsetClass(UWidgetFinderToolset::StaticClass());
			}
		}
	};
}

IMPLEMENT_MODULE(UE::WidgetFinderToolset::Private::FWidgetFinderToolsetModule, WidgetFinderToolset);
