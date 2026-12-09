// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class CommonConversationGraph : ModuleRules
{
	public CommonConversationGraph(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CommonConversationRuntime",
				// the editing subsystem's public header derives from UEditorSubsystem and IToolsetProvider
				"EditorSubsystem",
				"ToolsetCore"
			}
			);
			
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"BlueprintGraph",
				"CoreUObject",
				"Engine",
				"Slate",
				"SlateCore",
				"GraphEditor",
				"AIGraph",
				"AIModule",
				"UnrealEd",
				"KismetWidgets",
				"ToolMenus",
				"PropertyEditor",
				"GameplayTags",
				// AssetScriptingUtils.h: the editing subsystem's asset access checks and virtual paths
				"AssetTools",
				// IAssetRegistry: the database asset gathers
				"AssetRegistry",
				// UGameFeaturesSubsystem::FilterInactivePluginAssets: the editing subsystem's active database paths
				"GameFeatures"
			}
			);
	}
}
