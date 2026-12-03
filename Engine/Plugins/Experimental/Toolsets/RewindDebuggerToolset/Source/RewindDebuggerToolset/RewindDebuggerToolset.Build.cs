// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class RewindDebuggerToolset : ModuleRules
	{
		public RewindDebuggerToolset(ReadOnlyTargetRules Target) : base(Target)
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
					"LevelEditor",
					"RewindDebuggerInterface",
					"RewindDebuggerVLog",
					"Slate",
					"TraceServices",
					"UnrealEd",
				}
			);
		}
	}
}
