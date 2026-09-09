// Copyright Epic Games, Inc. All Rights Reserved.

#include "AgentPluginToolset.h"
#include "AgentPluginToolsetAsync.h"
#include "AgentPluginToolsetLog.h"
#include "Modules/ModuleManager.h"
#include "ToolsetRegistry/UToolsetRegistry.h"

DEFINE_LOG_CATEGORY(LogAgentPluginToolset);

namespace UE::AgentPluginToolset::Private
{
	class FModule : public IModuleInterface
	{
	public:
		virtual void StartupModule() override
		{
			InitializeTrackedAsyncWork();
			UToolsetRegistry::RegisterToolsetClass(UAgentPluginToolset::StaticClass());
		}

		virtual void ShutdownModule() override
		{
			UToolsetRegistry::UnregisterToolsetClass(UAgentPluginToolset::StaticClass());
			ShutdownTrackedAsyncWork();
		}
	};
}

IMPLEMENT_MODULE(UE::AgentPluginToolset::Private::FModule, AgentPluginToolset)
