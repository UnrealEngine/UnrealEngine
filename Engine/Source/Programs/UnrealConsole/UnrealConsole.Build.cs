// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;
using EpicGames.Core;
using UnrealBuildBase;

public class UnrealConsole: ModuleRules
{
	public UnrealConsole(ReadOnlyTargetRules Target) : base(Target)
	{
		// UCMcpIntegration.cpp needs ToolsetRegistry's private manifest-baker headers (the editor
		// subsystem path we skip would have hidden the access).
		string ToolsetRegistryPrivate = Path.Combine(
			Unreal.EngineDirectory.FullName,
			"Plugins", "Experimental", "ToolsetRegistry",
			"Source", "ToolsetRegistry", "Private");
		PrivateIncludePaths.Add(ToolsetRegistryPrivate);

		PrivateDependencyModuleNames.AddAll(
			"Core",
			"CoreUObject",
			"Engine",

			"AssetTools",
			"AssetRegistry",   // dump-thumbnail looks up FAssetData via IAssetRegistry
			"UnrealEd",
			"InterchangeImport",
			"AnimationDataController",  // statically linked: UAnimSequenceBase::PostLoad calls into it
			"PropertyAccessEditor",     // statically linked: AnimBlueprintExtension_PropertyAccess uses it at compile time

			"Sockets",      // -daemon mode TCP listener
			"Networking",   // FTcpSocketBuilder, IPv4 helpers

			"SourceControl",          // opt-in -p4 perforce integration
			"PerforceSourceControl",  // statically linked in monolithic build — required for StartupModule to register the provider

			// -mcp mode (see Target.cs for plugin enable + editor-module carveouts).
			"HTTPServer",            // MCP server HTTP listener
			"Json",
			"JsonUtilities",
			"DeveloperSettings",     // UModelContextProtocolSettings derives from UDeveloperSettings
			"ModelContextProtocol",
			"ModelContextProtocolEngine",
			"ToolsetRegistry",       // FToolsetRegistry, FToolset, UToolsetDefinition, JSON schema generator
			"EditorScriptingUtilities",  // UEditorAssetLibrary::SaveAsset/DuplicateAsset/DeleteAsset for mutation tools

			// Engine Toolsets modules. EnablePlugins alone does NOT pull these into a non-editor Program
			// target (EditorOnly/Type:Editor); like ToolsetRegistry above they only enter the build as
			// explicit code dependencies. They link fine headless even when they drag heavy editor trees
			// (UMGEditor/NiagaraEditor/PCGEditor/...), and the Startup() scan registers all of them.
			//
			// Removed:
			//   DataRegistryToolset    — ListRegistries hard-crashes the server headless.
			//   PerfToolset            — GPU/frame profiling is meaningless in a frameless -nullrhi tool; its
			//                            GpuProfiler/Stats tools hang waiting for a rendered frame.
			//   AutomationTestToolset  — discovers/runs automation tests via IAutomationControllerManager, but
			//                            bForceDisableAutomationTests=true (Target.cs) sets WITH_AUTOMATION_TESTS=0,
			//                            compiling out every test class, so it would find nothing to run.

			// Verified usable headless (returned real data when invoked):
			"ConfigSettingsToolset", "DataflowAgent", "EditorToolset", "GameFeaturesToolset",
			"GameplayTagsToolset", "GASToolsets", "NiagaraToolsets", "PCGToolset",
			"PluginToolset", "RewindDebuggerToolset",

			// Untested headless, and likely GUI/editor-only — registered but not verified to do anything
			// useful without a live editor/world (SlateInspectorToolset is confirmed: "Slate not initialized").
			"AIModuleToolset", "AnimationAssistantToolset", "ConversationToolset",
			"MCPClientToolset", "MVVMToolset", "PhysicsToolsets", "SlateInspectorToolset",
			"StateTreeToolset", "UMGToolSet", "WidgetAnimationToolset", "WorldConditionsToolset",

			"RenderCore", //!
			"RHI", //!
			"SlateCore" //!
		);

	}
}
