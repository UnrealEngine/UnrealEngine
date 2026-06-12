// Copyright Epic Games, Inc. All Rights Reserved.

#include "UCMcpIntegration.h"
#include "UCMcpToolsetAdapter.h"

#include "IModelContextProtocolModule.h"
#include "Templates/UniquePtr.h"
// ToolsetRegistry private headers (UnrealConsole.Build.cs adds Private/ to our include path).
#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/ToolsetManifestBaker.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetRegistryManifest.h"

namespace UE::UnrealConsole::MCP
{
	namespace Private
	{
		TUniquePtr<UE::ToolsetRegistry::FToolsetRegistry> GRegistry;
		TUniquePtr<FToolsetRegistryToolAdapterManager> GAdapterManager;
		FDelegateHandle GRefreshToolsHandle;
	}

	void Init()
	{
		using namespace Private;

		if (GRegistry.IsValid())
		{
			return;
		}

		GRegistry = MakeUnique<UE::ToolsetRegistry::FToolsetRegistry>();
		GAdapterManager = MakeUnique<FToolsetRegistryToolAdapterManager>();

		// Re-register adapters when ModelContextProtocol.RefreshTools fires (mirrors the editor module).
		if (IModelContextProtocolModule* Module = IModelContextProtocolModule::Get())
		{
			GRefreshToolsHandle = Module->OnRefreshTools().AddLambda([]()
			{
				if (GAdapterManager.IsValid())
				{
					GAdapterManager->RegisterTools();
				}
			});
		}

		GAdapterManager->RegisterTools();
	}

	void Shutdown()
	{
		using namespace Private;

		if (IModelContextProtocolModule* Module = IModelContextProtocolModule::Get())
		{
			Module->OnRefreshTools().Remove(GRefreshToolsHandle);
		}
		GRefreshToolsHandle.Reset();

		if (GAdapterManager.IsValid())
		{
			GAdapterManager->DeregisterTools(false);
			GAdapterManager.Reset();
		}

		GRegistry.Reset();
	}

	UE::ToolsetRegistry::FToolsetRegistry* GetToolsetRegistry()
	{
		return Private::GRegistry.Get();
	}

	bool RegisterToolsetClass(UClass* ToolsetClass)
	{
		using namespace UE::ToolsetRegistry;

		if (!Private::GRegistry.IsValid())
		{
			UE_LOGF(LogToolsetRegistry, Warning,
				"UnrealConsole MCP: RegisterToolsetClass called before Init()");
			return false;
		}
		if (!ToolsetClass)
		{
			UE_LOGF(LogToolsetRegistry, Warning, "UnrealConsole MCP: null toolset class");
			return false;
		}

		// Mirrors UToolsetRegistry::RegisterToolsetClass minus the editor subsystem lookup.
		FToolsetManifestEntry Entry = BakeEntryForToolsetClass(ToolsetClass);
		const FString ToolsetName = FFunctionLibraryToolset::GetToolsetClassName(ToolsetClass);
		if (Entry.Tools.IsEmpty())
		{
			UE_LOGF(LogToolsetRegistry, Warning,
				"UnrealConsole MCP: toolset '%ls' has no AICallable tools — skipping", *ToolsetName);
			return false;
		}

		TSharedPtr<FFunctionLibraryToolset> Toolset = MakeShared<FFunctionLibraryToolset>(MoveTemp(Entry));
		const bool bOk = Private::GRegistry->RegisterToolset(Toolset);
		if (bOk)
		{
			UE_LOGF(LogToolsetRegistry, Display, "UnrealConsole MCP: registered toolset '%ls'", *ToolsetName);
		}
		else
		{
			UE_LOGF(LogToolsetRegistry, Warning, "UnrealConsole MCP: failed to register toolset '%ls'", *ToolsetName);
		}
		return bOk;
	}
}
