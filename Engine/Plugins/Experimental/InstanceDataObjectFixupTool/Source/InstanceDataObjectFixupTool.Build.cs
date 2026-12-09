// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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