// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Registration of Fuel's own UToolsetDefinition subclasses into the process-wide
// ToolsetRegistry. Exposing registered toolsets over MCP (the list_toolsets / describe_toolset /
// call_tool meta-tools and the adapter) is handled by the engine's ModelContextProtocolEditor
// module, loaded in FuelStartup — not here.

#pragma once

#include "Templates/Function.h"

class UClass;

namespace UE::Fuel::MCP
{
	// Register a UToolsetDefinition subclass with the process-wide ToolsetRegistry via the public
	// UToolsetRegistry API. Idempotent: skips classes already registered by their owning module.
	// Returns true if the class is registered on return.
	bool RegisterToolsetClass(UClass* ToolsetClass);

	// Registers every loaded toolset class Filter accepts, leaving out the registry's own test fixtures
	void RegisterToolsetClasses(TFunctionRef<bool(const UClass&)> Filter);
}
