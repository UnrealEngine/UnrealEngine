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
				"RHI",
			}
		);

		if (Target.Type != TargetType.Server)
		{
			PrivateDependencyModuleNames.Add("Renderer");
		}

		PublicIncludePathModuleNames.AddRange(
			new string[] {
				"CascadeRuntime",
			}
		);
	}
}
