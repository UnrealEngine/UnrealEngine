// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class LiveCodingToolsetTests : ModuleRules
	{
		public LiveCodingToolsetTests(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(new string[]
			{
				"AsyncFunctionResult",
				"Core",
				"CoreUObject",
				"CQTest",
				"Engine",
				"LiveCodingToolset",
				"ToolsetRegistry",
				"ToolsetRegistryEditor",
				"UnrealEd",
			});
		}
	}
}
