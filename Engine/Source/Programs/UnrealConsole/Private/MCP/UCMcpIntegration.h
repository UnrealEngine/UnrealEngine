// Copyright Epic Games, Inc. All Rights Reserved.

// Owns the process-wide ToolsetRegistry + MCP adapter manager. Replaces ModelContextProtocolEditor's
// editor-subsystem hookup with an explicit Init/Shutdown UnrealConsole calls.

#pragma once

class UClass;
namespace UE::ToolsetRegistry { class FToolsetRegistry; }

namespace UE::UnrealConsole::MCP
{
	// Construct registry + adapter manager, register meta-tools. Idempotent across ModelContextProtocol.RefreshTools.
	void Init();

	// Deregister tools and drop the registry. Called from FUnrealConsole::Shutdown before module unload.
	void Shutdown();

	// Register a UToolsetDefinition subclass with our owned registry. Returns true on success.
	bool RegisterToolsetClass(UClass* ToolsetClass);

	// Singleton FToolsetRegistry, or nullptr before Init(). Used by the adapter's GetToolsetRegistry shim.
	UE::ToolsetRegistry::FToolsetRegistry* GetToolsetRegistry();
}
