// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

// Thin launch module for UnrealConsole.exe. The implementation lives in the UnrealConsoleRuntime
// plugin (enabled via UnrealConsole.Target.cs); this module only provides the entry point and reaches
// the plugin through IUnrealConsoleRuntimeModule in UnrealConsoleRuntimeAPI.
public class UnrealConsole : ModuleRules
{
	public UnrealConsole(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"UnrealConsoleRuntimeAPI",
		});
	}
}
