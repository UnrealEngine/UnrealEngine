// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class RewindDebuggerVLogToolsetTests : ModuleRules
	{
		public RewindDebuggerVLogToolsetTests(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"CQTest",
					"Engine",
					"RewindDebuggerVLogToolset",
				}
			);
		}
	}
}
