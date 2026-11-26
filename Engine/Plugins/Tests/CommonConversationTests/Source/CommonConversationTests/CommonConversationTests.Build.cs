// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CommonConversationTests : ModuleRules
{
	public CommonConversationTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"UnrealEd",
				"AssetRegistry",
				"AssetTools",
				"GameplayTags",
				"GameFeatures",
				"AIGraph",
				// FKismetEditorUtilities::CompileBlueprint
				"BlueprintGraph",
				"GraphEditor",
				"CommonConversationRuntime",
				"CommonConversationGraph"
			}
			);
	}
}
