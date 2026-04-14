// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class SlateBaseRenderer : ModuleRules
{
	public SlateBaseRenderer(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"Slate",
				"SlateCore"
			}
		);

		if (Target.bCompileAgainstEngine)
		{
//TODOYO			PrivateDefinitions.Add("UE_SLATE_NULL_RENDERER_WITH_ENGINE=1");
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"Engine"
				});
		}
		else
		{
//TODOYO			PrivateDefinitions.Add("UE_SLATE_NULL_RENDERER_WITH_ENGINE=0");
		}
	}
}
