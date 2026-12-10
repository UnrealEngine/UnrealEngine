// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class BehaviorTreeEditor : ModuleRules
{
	public BehaviorTreeEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		// the editing and inspection subsystems' public headers derive from UEditorSubsystem, the editing one also from IToolsetProvider
		// the inspection headers carry FGameplayTag
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"EditorSubsystem",
				"GameplayTags",
				"ToolsetCore",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AIGraph",
				"AIModule",
				"ApplicationCore",
				"AssetDefinition",
				"AssetRegistry",
				"AssetTools",
				"BlueprintGraph",
				"ContentBrowserData",
				"Core",
				"CoreUObject",
				"EditorStyle",
				"EditorWidgets",
				"Engine",
				"GraphEditor",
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