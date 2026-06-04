// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CascadeVertexFactories : ModuleRules
{
	public CascadeVertexFactories(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"Engine",
				"Projects",
				"RenderCore",
				"Renderer",
				"RHI",
			}
		);

		PublicIncludePathModuleNames.AddRange(
			new string[] {
				"CascadeRuntime",
			}
		);
	}
}
