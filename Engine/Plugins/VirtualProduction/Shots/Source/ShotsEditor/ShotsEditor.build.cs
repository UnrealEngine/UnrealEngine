// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class ShotsEditor : ModuleRules
	{
		public ShotsEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[]
				{
				}
			);

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"DeveloperSettings",
					"Engine",
					"InputCore",
					"LevelSequence",
					"LevelSequenceEditor",
					"MovieScene",
					"MovieSceneTools",
					"NamingTokens",
					"Projects",
					"Slate",
					"SlateCore",
					"SourceControl",
					"TimeManagement",
					"UnrealEd",
					"WorkspaceMenuStructure"
				}
			);
		}
	}
}
