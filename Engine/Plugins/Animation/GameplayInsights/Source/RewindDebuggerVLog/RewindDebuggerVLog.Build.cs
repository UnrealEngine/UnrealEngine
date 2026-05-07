// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class RewindDebuggerVLog : ModuleRules
	{
		public RewindDebuggerVLog(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"DebugDraw",
				"DeveloperSettings",
				"Engine",
				"GameplayInsights",
				"InputCore",
				"LogVisualizer",
				"RewindDebuggerInterface",
				"RewindDebuggerRuntime",
				"RewindDebuggerVLogRuntime",
				"Settings",
				"Slate",
				"SlateCore",
				"ToolMenus",
				"TraceAnalysis",
				"TraceBasedDebuggers",
				"TraceServices",
				"UnrealEd"
			});
		}
	}
}

