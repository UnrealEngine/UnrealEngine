// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class InterchangeSceneGraphExport : ModuleRules
	{
		public InterchangeSceneGraphExport(ReadOnlyTargetRules Target) : base(Target)
		{
			PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"Engine",
				// EntityFramework runtime modules providing the prefab/entity/component types.
				"Component",   // MeshEntityComponent
				"Entity",      // UEntityPrefab, verse::entity, transform_component, GetGlobalFTransform
				"EntityLevel", // ALevelEntity
				"VerseNative",
				// Interchange export framework.
				"InterchangeCore",   // UInterchangeBaseNodeContainer, UInterchangeWriterBase, base node
				"InterchangeNodes",  // UInterchangeSceneNode, UInterchangeMeshNode, transform node
				"InterchangeEngine", // UInterchangeManager
			}
			);

			PrivateDependencyModuleNames.AddRange(
			new string[] {
				"DesktopPlatform",  // SaveFileDialog
				"LevelEditor",      // FLevelEditorModule / Commands / ActionCallbacks, ILevelEditor
				"Slate",
				"SlateCore",
				"ToolMenus",        // actor context menu
				"UnrealEd",         // UExporter, GEditor, UAssetExportTask, FEditorDirectories
				"Verse",
			}
			);

			if (Target.bBuildEditor)
			{
				// TEDS entity-selection helpers (UE::SceneGraphEditorUtil::ForEachSelectedEntityInTEDS etc.).
				PrivateDependencyModuleNames.Add("EntityEditor");
			}
		}
	}
}
