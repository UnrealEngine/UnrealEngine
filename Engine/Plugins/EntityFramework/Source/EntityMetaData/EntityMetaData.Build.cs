// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealBuildTool.Rules
{
	public class EntityMetaData : ModuleRules
	{
		public EntityMetaData(ReadOnlyTargetRules Target) : base(Target)
		{
			PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"CoreUObject",
					"Engine",
					"EditorSubsystem", // UEditorSubsystem, the base of UEntityClassMetaData
					"Entity",
					"VerseNative", // Entity's public headers expand Verse interop macros that call VERSENATIVE_API functions
				});

			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"AssetRegistry", // FPackageReader, used to read package headers without loading them
					// MeshComponentMetaData.h, the mesh component readers (EntityMetaDataReaders, EntityMetaDataResolve)
					"Component",
					// GEditor and UEditorEngine::Save (EntityClassMetaData, the verify commandlet), the editor delegates the package watcher
					// binds to (FPackageWatcher)
					"UnrealEd",
					// IPluginManager: a plugin mounted while editing may register redirects (UEntityWorldMetaData); also whether the test plugin
					// whose classes a test uses is enabled
					"Projects",
				});

			// The entity metadata tests (Private/Tests, compiled with the automation tests): the content they build and edit (levels,
			// prefabs, Verse types and materials), the Verse rebuilds of the tests that change Verse code, the source control provider set
			// to None while a test saves its temporary content, and the uncontrolled changelist its deleted files are removed from (and
			// Projects, above). None of these modules depends on EntityMetaData.
			if (Target.WithAutomationTests)
			{
				PrivateDependencyModuleNames.AddRange(
					new string[]
					{
						"AssetTools", // asset duplicates, renames and moves
						"BlueprintGraph", // FKismetEditorUtilities::CompileBlueprint, which a structural edit to a prefab template goes through
						"EntityLevel", // SceneGraphUtil, ALevelEntity
						"MaterialEditor", // UMaterialEditingLibrary: the graph of the test material
						"Solaris", // ISolarisModule: the Verse package list, gathered again after a test changes a setting Solaris reads when gathering it
						"SolarisLoadCompiler", // Verse rebuilds
						"SourceControl",
						"UncontrolledChangelists", // the test content folders' files removed from the default uncontrolled changelist when the folders are deleted
						"VerseAssets",
						"VerseAssetsEditor", // UE::VerseAssetsEditor: material slot and parameter edits as the details panel makes them
						"VerseColors",
					});
			}
		}
	}
}
