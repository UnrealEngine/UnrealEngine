// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class ModularViewports : ModuleRules
	{
		public ModularViewports(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange([
				"Core",
			]);

			PrivateDependencyModuleNames.AddRange([
				"CoreUObject",
				"Engine",
				"RenderCore",
				"Renderer",
				"RHI",
				"Slate",
				"SlateCore",
			]);
		}
	}
}
