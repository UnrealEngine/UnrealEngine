// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class RewindDebuggerToolset : ModuleRules
	{
		public RewindDebuggerToolset(ReadOnlyTargetRules Target) : base(Target)
		{
		// UE 5.9 compat (MCP-6): selects the 5.9 side of this module's compat hunks (Engine/Extras/UE59/ports/tools.md)
		PrivateDefinitions.Add("UE59_COMPAT=1");

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"ToolsetCore",
					"ToolsetRegistry",
					"ToolsetRegistryEditor",
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"EditorSubsystem",
					"Engine",
					"GameplayInsights",
					"Json",
					"RewindDebuggerInterface",
					"TraceServices",
					"UnrealEd",
				}
			);
		}
	}
}
