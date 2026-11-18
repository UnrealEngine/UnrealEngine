// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class SmartObjectsEditorModule : ModuleRules
	{
		public SmartObjectsEditorModule(ReadOnlyTargetRules Target) : base(Target)
		{
			CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Warning;

			PublicIncludePaths.AddRange(
			new string[] {
			}
			);

			PublicDependencyModuleNames.AddRange(
			new string[] {
				"AdvancedPreviewScene",
				"Core",
				"CoreUObject",
				"EditorSubsystem",
				"Engine",
				"GameplayTags",
				"SmartObjectsModule",
				"SourceControl",
				"UnrealEd",
				"WorldConditions",
			}
			);

			PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ApplicationCore",
				"AssetDefinition",
				"BlueprintGraph",
				"ComponentVisualizers",
				"EditorFramework",
				"EditorViewport",
				"InputCore",
				"PropertyAccessEditor",
				"PropertyBindingUtils",
				"PropertyBindingUtilsEditor",
				"PropertyEditor",
				"RenderCore",
				"Slate",
				"SlateCore",
				"StructUtilsEditor",
				"ToolWidgets",
				"ToolMenus",
				"EditorStyle"
			}
			);

			PrivateIncludePathModuleNames.AddRange(
			new string[] {
				"StructViewer",
			}
			);
		}

	}
}
