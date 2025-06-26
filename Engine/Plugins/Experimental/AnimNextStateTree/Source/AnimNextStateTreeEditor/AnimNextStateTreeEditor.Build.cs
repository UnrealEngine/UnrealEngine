// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class AnimNextStateTreeEditor : ModuleRules
	{
		public AnimNextStateTreeEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
				    "AnimNextStateTree",
				    "MessageLog",
				    "EditorInteractiveToolsFramework",
				    "InteractiveToolsFramework",
				    "EditorFramework",
				    "UAF",
				    "UnrealEd",
				    "AssetDefinition",
					"UAFAnimGraph",
				    "RigVM",
				    "StructUtilsEditor",
				    "PropertyEditor",
					"ToolMenus"
			    });

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"WorkspaceEditor",
					"StateTreeEditorModule",
					"StateTreeModule",
					"PropertyBindingUtils",
					"AnimNextStateTreeUncookedOnly",
					"UAFEditor",
					"SlateCore",
					"EditorSubsystem",
					"Engine",
					"Slate",
					"RigVMDeveloper",
					"UAFUncookedOnly"
				}
			);
		}
	}
}