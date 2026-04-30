// Copyright Epic Games, Inc. All Rights Reserved.

using System.Linq;
using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool.Rules
{
	[SupportedPlatformGroups("Windows")]
	public class GPUReshapeEditor : ModuleRules
	{
		public GPUReshapeEditor(ReadOnlyTargetRules Target) : base(Target)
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
				"RHI",
				"Json"
			);

			AddEngineThirdPartyPrivateStaticDependencies(Target, "GPUReshapeNative");
			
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
