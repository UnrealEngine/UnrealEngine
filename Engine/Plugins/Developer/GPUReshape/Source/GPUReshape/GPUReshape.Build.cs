// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;

namespace UnrealBuildTool.Rules
{
	[SupportedPlatformGroups("Windows")]
	public class GPUReshape : ModuleRules
	{
		public GPUReshape(ReadOnlyTargetRules Target) : base(Target)
        {
			PublicDependencyModuleNames.AddAll(
				"InputDevice",
				"RenderCore"
			);

			PrivateDependencyModuleNames.AddAll(
				"Core",
				"CoreUObject",
				"Engine",
				"InputCore",
				"Projects",
				"RHI"
			);

			if (Target.bBuildEditor)
			{
				DynamicallyLoadedModuleNames.Add("LevelEditor");

				PrivateDependencyModuleNames.AddAll(
					"Slate", 
					"SlateCore",
					"EditorFramework",
					"UnrealEd",
					"MainFrame",
					"GameProjectGeneration",
					"ToolMenus"
				);
			}
		}
	}
}
