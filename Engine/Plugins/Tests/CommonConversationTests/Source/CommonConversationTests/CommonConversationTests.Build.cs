// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
