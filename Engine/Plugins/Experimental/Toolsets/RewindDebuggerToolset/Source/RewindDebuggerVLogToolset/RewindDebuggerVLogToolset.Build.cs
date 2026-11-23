// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class RewindDebuggerVLogToolset : ModuleRules
	{
		public RewindDebuggerVLogToolset(ReadOnlyTargetRules Target) : base(Target)
		{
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
					"RewindDebuggerVLog",
					"TraceServices",
					"UnrealEd",
				}
			);
		}
	}
}
