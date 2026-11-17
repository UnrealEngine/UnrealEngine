// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class InstanceDataObjectFixupTool : ModuleRules
	{
		public InstanceDataObjectFixupTool(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
				new string[] {
					"Core",
					"Engine",
					"CoreUObject",
				}
			);
			
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"SlateCore",
					"Slate",
					"PropertyEditor", 
					"WorkspaceMenuStructure", 
					"UnrealEd",
					"UnsavedAssetsTracker",
					"TedsActorCompatibility",
					"TedsAlerts",
					"TypedElementFramework",
					"Json",
					"TedsTypeInfo",
					"TedsOperations",
					"TedsQueryStack",
					"TedsTableViewer",
					"InputCore",
					"ToolWidgets",
					"EditorStyle",
					"LevelEditor",
					"TypedElementRuntime",
					"Component",
					"Entity",
					"EntityEditor",
					"EntityLevel",
					"EntityPrefabEditor",
					"SceneOutliner",
					"TedsVersePathRegistry",
					"TedsEditorCompatibility",
					"TedsEverythingPicker",
					"VerseNative",
				}
			);

			// This module needs AutoRTFM so disable the auto-disable since its in an editor-only plugin.
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled;
		}
	}
}