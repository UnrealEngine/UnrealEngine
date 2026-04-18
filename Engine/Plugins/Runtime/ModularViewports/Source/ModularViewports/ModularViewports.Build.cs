// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class ModularViewports : ModuleRules
	{
		public ModularViewports(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange([
				"Core",
				"Engine",
			]);

			PrivateDependencyModuleNames.AddRange([
				"ApplicationCore",
				"CoreUObject",
				"InputCore",
				"RenderCore",
				"Renderer",
				"RHI",
				"Slate",
				"SlateCore",
			]);
		}
	}
}
