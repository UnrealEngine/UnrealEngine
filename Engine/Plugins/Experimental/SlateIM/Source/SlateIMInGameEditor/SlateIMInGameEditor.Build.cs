// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class SlateIMInGameEditor : ModuleRules
{
	public SlateIMInGameEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"LevelEditor",
				"Slate",
				"SlateCore",
				"SlateIMInGame",
				"WorkspaceMenuStructure",
			}
		);
	}
}
