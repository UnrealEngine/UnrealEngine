// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class WasmMapPakDownloader: ModuleRules
	{
		public WasmMapPakDownloader(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"Slate",
					// ... add other public dependencies that you statically link with here ...
				}
			);
		}
	}
}
