// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class UAFSandboxStateTreeUXEditor : ModuleRules
{
	public UAFSandboxStateTreeUXEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"InputCore",
				"Slate",
				"SlateCore",
				"UnrealEd",
				"EditorWidgets",
				"EditorSubsystem",
				"GameplayTags",
				"StateTreeModule",
				"StateTreeEditorModule",
				"WorkspaceEditor",
				"UAFStateTree",
				"UAFAnimGraph",
				"UAFAnimNode",
				"UAFAnimNodeEditor",
				"UAF",
				"UAFUncookedOnly",
				"RigVM",
				"RigVMDeveloper",
				"ContentBrowser",
				"AssetRegistry",
				"AssetTools",
				"PropertyEditor",
				"GraphEditor",
				"ToolMenus",
				"PropertyBindingUtils",
				"Projects",
			});
	}
}
