// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class GridSampleGrass : ModuleRules
{
	public GridSampleGrass(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"GeometryCore",
			"Landscape",
			"Chaos",
			"Projects",
			"RenderCore",
			"RHI"
		});

		if (Target.bBuildEditor)
		{
			// GEditor's preview platform change delegate.
			PrivateDependencyModuleNames.Add("UnrealEd");
			// Details panel buttons for the grass component.
			PrivateDependencyModuleNames.AddRange(new string[] { "PropertyEditor", "Slate", "SlateCore" });
			// The Delete key for the exclusion outline points in the viewport.
			PrivateDependencyModuleNames.Add("InputCore");
		}
		// The grass renderer hooks call Renderer functions and compile out of dedicated server builds.
		if (Target.Type != TargetType.Server)
		{
			PrivateDependencyModuleNames.Add("Renderer");
		}
	}
}
