// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

// Shared implementation of UnrealConsole's startup, run-mode dispatch and MCP integration. A plugin
// (not an engine module) so it may depend on other plugins (ToolsetRegistry, MCP, EditorScripting...).
// Built as a DLL for the editor (runtime-loaded by UnrealEditor.exe -unrealconsole after plugin
// discovery) and statically linked into the monolithic UnrealConsole.exe. Keeping the plugin-
// dependent code here rather than in the Launch module / exe is what avoids load-time plugin imports
// on the executable - see UnrealConsoleBoot.cpp.
public class UnrealConsoleRuntime : ModuleRules
{
	public UnrealConsoleRuntime(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"PhysicsCore",
			"UnrealEd",
			"EditorSubsystem",
			"Projects",
			"GameplayTags",
			"UnrealConsoleRuntimeAPI",

			"AssetTools",
			"AssetRegistry",
			"DerivedDataCache",
			"EditorScriptingUtilities",
			"InterchangeImport",
			"AnimationDataController",
			"PropertyAccessEditor",

			"Sockets",
			"Networking",

			"SourceControl",
			"PerforceSourceControl",

			"HTTPServer",
			"Json",
			"JsonUtilities",
			"DeveloperSettings",
			"ModelContextProtocol",
			"ModelContextProtocolEngine",
			// ModelContextProtocolEditor owns the ToolsetRegistry->MCP bridge (meta-tools + adapter);
			// loaded at startup so UnrealConsole no longer hand-rolls its own adapter/tool-search.
			"ModelContextProtocolEditor",
			// ToolsetRegistry provides the public UToolsetRegistry::RegisterToolsetClass API used by
			// UCMcpIntegration; ToolsetRegistryEditor provides UToolsetLibrary (SetObjectProperties, ...)
			// used by UCAssetToolset. ToolsetRegistryEngine (the GEngine-backed WorldContextObject
			// resolver) is intentionally NOT pulled in: UnrealConsole is headless with no GEngine.
			// ToolsetCore provides IToolsetProvider/UToolsetProvider, named directly in
			// UnrealConsoleStartup.cpp's UToolsetProvider::StaticClass() call.
			"ToolsetCore",
			"ToolsetRegistry",
			"ToolsetRegistryEditor",

			"RenderCore",
			"RHI",
			"SlateCore",
		});

		// IPythonScriptPlugin only: the plugin is reached through its module interface at runtime, never linked
		PrivateIncludePathModuleNames.Add("PythonScriptPlugin");
	}
}
