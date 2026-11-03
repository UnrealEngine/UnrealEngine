// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class DoodleSlate : ModuleRules
{
	public DoodleSlate(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		bAllowUETypesInNamespaces = true;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Doodle",
				"Engine",
				"Slate",
				"SlateCore",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"InputCore",
				"Projects",
				"RHI",
				"RenderCore",
				"Renderer",
			}
		);

		PrivateIncludePathModuleNames.AddRange(
			new string[]
			{
				"StylusInputTypes",
			}
		);
	}
}
