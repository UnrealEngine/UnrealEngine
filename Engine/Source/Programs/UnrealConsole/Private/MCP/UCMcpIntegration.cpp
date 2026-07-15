// Copyright Epic Games, Inc. All Rights Reserved.

#include "UCMcpIntegration.h"
#include "UCMcpToolsetAdapter.h"

#include "IModelContextProtocolModule.h"
#include "Templates/UniquePtr.h"
// ToolsetRegistry private headers (UnrealConsole.Build.cs adds Private/ to our include path).
#include "ToolsetRegistry/FunctionLibraryToolset.h"
#include "ToolsetRegistry/Module.h"
#include "ToolsetRegistry/ManifestBaker.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#include "ToolsetRegistry/ToolsetRegistryManifest.h"

namespace UE::UnrealConsole::MCP
{
	namespace Private
	{
		// Non-owning: the ToolsetRegistry module owns the process-wide registry and destroys it on its
		// own shutdown. We only hold a borrowed pointer to it.
		UE::ToolsetRegistry::FToolsetRegistry* GRegistry = nullptr;
		TUniquePtr<FToolsetRegistryToolAdapterManager> GAdapterManager;
		FDelegateHandle GRefreshToolsHandle;
	}

	void Init()
	{
		using namespace Private;

		if (GRegistry != nullptr)
		{
			return;
		}

		// Use the process-wide registry owned by the ToolsetRegistry module (its constructor is private
		// to that module, so we borrow rather than construct one here).
		GRegistry = UE::ToolsetRegistry::FToolsetRegistry::Get();
		if (GRegistry == nullptr)
		{
			UE_LOGF(LogToolsetRegistry, Warning,
				"UnrealConsole MCP: ToolsetRegistry module not loaded — MCP toolsets unavailable");
			return;
		}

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

		// Borrowed pointer — clear it, but the module owns the lifetime.
		GRegistry = nullptr;
	}

	UE::ToolsetRegistry::FToolsetRegistry* GetToolsetRegistry()
	{
		return Private::GRegistry;
	}

	bool RegisterToolsetClass(UClass* ToolsetClass)
	{
		using namespace UE::ToolsetRegistry;

		if (Private::GRegistry == nullptr)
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