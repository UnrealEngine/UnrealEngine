// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class VerseStateTreeEditor : ModuleRules
	{
		public VerseStateTreeEditor(ReadOnlyTargetRules Target) : base(Target)
		{
			CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

			bAllowUETypesInNamespaces = true;

			PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
			}
			);

			PrivateDependencyModuleNames.AddRange(
			new string[] {
				"BlueprintGraph",
				"EditorFramework",
				"Engine",
				"InputCore",
				"PropertyBindingUtils",
				"Slate",
				"SlateCore",
				"StateTreeModule",
				"StateTreeEditorModule",
				"StructUtilsEditor",
				"ToolMenus",
				"UnrealEd",
				"WorkspaceEditor",
			}
			);
		}
	}
}
