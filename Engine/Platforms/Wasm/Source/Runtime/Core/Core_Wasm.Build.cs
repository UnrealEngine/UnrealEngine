// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P1.2): Core for Wasm. UBT adds this folder's Public and Private to Core when it builds for
// Wasm (a <Module>_<Platform> rules subclass in the mirrored path).

using UnrealBuildTool;

public class Core_Wasm : Core
{
	public Core_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("zlib");
		PublicDefinitions.Add("PLATFORM_SUPPORTS_LLM=0");
		// w169: the memory Init line names the link's allocator (the Malloc target rule); private, so an allocator A/B rebuilds Core only
		PrivateDefinitions.Add("WASM_MALLOC_NAME=\"" + Target.WasmPlatform.Malloc + "\"");
	}
}
