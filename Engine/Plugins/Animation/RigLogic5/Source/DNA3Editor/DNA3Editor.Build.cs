// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class DNA3Editor : ModuleRules
	{
		public DNA3Editor(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"UnrealEd",
					"DNA3Module",
					"DNA3Lib"
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Engine",
					"EditorFramework",
					"AssetDefinition",
					"PropertyEditor",
					"DetailCustomizations",
					"EditorWidgets",
					"DeveloperSettings",
					"RL5Module",
					"AssetRegistry",
					"Slate",
					"SlateCore",
					"MainFrame",
					"RigLogicLib",
					"InputCore"
				}
			);
		}
	}
}
