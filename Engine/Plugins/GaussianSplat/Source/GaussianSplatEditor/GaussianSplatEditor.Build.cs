// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class GaussianSplatEditor : ModuleRules
	{
		public GaussianSplatEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"CoreUObject",
					"Engine",
					"Slate",
					"SlateCore",
					"RenderCore",
					"RHI",
					"AssetDefinition",
					"EditorFramework",
					"UnrealEd",
					"AssetTools",
					"GaussianSplat"
				}
			);
		}
	}
}
