// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class GameplayMessagesEditor : ModuleRules
{
	public GameplayMessagesEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
		new string[]
			{
				"BlueprintGraph",
				"Core",
				"CoreUObject",
				"Engine",
				"KismetCompiler",
				"PropertyEditor",
				"GameplayMessages",
				"GameplayTagsEditor",
				"UnrealEd"
			}
        );

		PublicIncludePathModuleNames.AddRange(
			new string[]
			{
				"BlueprintGraph",
			}
			);
	}
}
