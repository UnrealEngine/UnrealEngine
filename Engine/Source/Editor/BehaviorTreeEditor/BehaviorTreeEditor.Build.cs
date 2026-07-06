// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class BehaviorTreeEditor : ModuleRules
{
	public BehaviorTreeEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AIGraph",
				"AIModule",
				"ApplicationCore",
				"AssetDefinition",
				"BlueprintGraph",
				"Core",
				"CoreUObject",
				"EditorStyle",
				"EditorWidgets",
				"Engine",
				"GraphEditor",
				"GameplayTags",
				"InputCore",
				"KismetWidgets",
				"PropertyEditor",
				"RewindDebuggerInterface",
				"Slate",
				"SlateCore",
				"ToolMenus",
				"TraceServices",
				"UnrealEd",
			}
		);

		PrivateIncludePathModuleNames.AddRange(
			new string[]
			{
				"AudioEditor",
			}
		);
	}
}