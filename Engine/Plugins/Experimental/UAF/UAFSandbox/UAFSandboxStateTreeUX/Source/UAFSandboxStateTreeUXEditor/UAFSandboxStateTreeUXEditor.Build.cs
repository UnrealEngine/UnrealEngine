// Copyright Epic Games, Inc. All Rights Reserved.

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
