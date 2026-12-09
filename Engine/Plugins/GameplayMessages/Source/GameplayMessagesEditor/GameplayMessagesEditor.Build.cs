// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
