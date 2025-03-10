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
					"AssetDefinition",
					"AssetTools",
					"ClassViewer",
					"Core",
					"CoreUObject",
					"DesktopPlatform",
					"DeveloperSettings",
					"Engine",
					"InputCore",
					"Json",
					"JsonUtilities",
					"LevelSequence",
					"LevelSequenceEditor",
					"MovieScene",
					"MovieSceneTools",
					"NamingTokens",
					"Projects",
					"PropertyEditor",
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
