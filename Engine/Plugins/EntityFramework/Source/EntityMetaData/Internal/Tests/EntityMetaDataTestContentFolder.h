// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * The content folder of one entity metadata test (FScopedTestContentFolder) and the gym the tests build (Content::PrepareGym), shared by the
 * tests of the EntityMetaData module and of the metadata viewer (EntityEditor). Test-only and compiled only with the automation tests.
 *
 * It exists for the entity metadata viewer's tests, as EntityMetaDataInheritanceLevelsReportChecks.h does; not part of the module's public API.
 */

#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

class FAutomationTestBase;

namespace UE::EntityMetaData::Tests
{

/**
 * While alive: the source control provider set to None, so that the editor's save utilities neither check out nor mark for add what they
 * save; the provider restored on destruction. ISourceControlModule::SetProvider also writes the choice to the source control settings file
 * (FSourceControlModule::SetCurrentSourceControlProvider saves them) and the module has no call that switches without saving, so an editor
 * that ends inside the scope (a crash) starts next time with the provider None; every other exit restores it.
 *
 * Restoring the provider initializes it without connecting (FSourceControlModule::SetCurrentSourceControlProvider: a connection is
 * synchronous), so a provider that was connected is connected again in the background (Login, asynchronous), as the user would from the
 * revision control menu; otherwise the editor would show revision control disconnected after the test.
 */
class FScopedSourceControlOff
{
public:
	ENTITYMETADATA_API FScopedSourceControlOff();
	ENTITYMETADATA_API ~FScopedSourceControlOff();

	UE_NONCOPYABLE(FScopedSourceControlOff);

private:
	FName ProviderToRestore;
	bool bWasAvailable = false;
};

/**
 * The temporary content of one test, for the scope of this object (declared at the start of the test, so that it runs on every return):
 * - a folder of its own, /Game/EntityMetaDataTests/<TestName>. Running one test in two editors at once on one project is not supported: both
 *   would use the same folder;
 * - the source control provider set to None for the scope (FScopedSourceControlOff);
 * - at the start, what an earlier run of the test left in the folder (an editor that crashed or was ended) unloaded and deleted, with the
 *   folder's external objects and external actors twins, and the folders made again, empty; the asset registry told of every package file
 *   deleted in the same frame (IAssetRegistry::ScanModifiedAssetFiles: a leftover of an editor that crashed is not loaded, so removing the
 *   loaded assets does not reach it, and the directory watcher reports the deletion on a later frame only);
 * - at the end: the test's package files checked as ManualOnly.EntityMetaData.PackageTables checks the test content
 *   (CheckPackageTablesUnder: what a test wrote is checked before it is deleted; bCheckPackageTables false for a test that damages its
 *   packages on purpose), a new blank map (nothing saved), every package below the folder unloaded (its external packages included,
 *   IsOwnedTestPackage) and its assets removed from the asset registry, the folder and its twins deleted on disk, then their parent folders
 *   when nothing else is left in them, and the registry told of every package file deleted (as at the start: a file the test saved and
 *   unloaded is not loaded); the files of the folder removed from the default uncontrolled changelist and the folder's maps from
 *   the level editor's per-map viewport settings (both are written for every saved file and opened map, in headless runs too, and never
 *   cleaned up); the class metadata told (NotifyPendingPackageChanges). A package that does not unload, or a folder that is not deleted, is
 *   an error added to the test: a leftover changes what a later test reads. A delete that fails is tried again for up to 10 s (logged when
 *   it needed more tries): another editor on the project can be reading one of the folder's files for a moment, its asset registry
 *   rescanning the files its directory watcher reported as changed, and that read does not share the file's deletion.
 * - at the end too, the files of the packages under /Temp the scope saw saved deleted, with their folders when nothing else is left in them,
 *   up to the folder of the world they belong to (the save of a map that was never saved writes the external packages of its entities
 *   under its untitled world, /Temp/Untitled_<N>, whose files are in the project's saved folder). Those world folders stay: the untitled
 *   worlds of editors running at once on one project share names, so another editor may be saving into one of them.
 * Editors running different tests at once on one project share the parent folders: making the folders at the start and deleting the
 * parents at the end are done under a lock of the project (FSystemWideCriticalSection), so that one editor never deletes a parent another
 * one is about to save into.
 * Within the scope the editor's save utilities never reach source control (the provider is None); prefabs are saved with SavePrefab.
 */
class FScopedTestContentFolder
{
public:
	ENTITYMETADATA_API FScopedTestContentFolder(FAutomationTestBase& InTest, const TCHAR* InTestName, bool bInCheckPackageTables = true);
	ENTITYMETADATA_API ~FScopedTestContentFolder();

	/** The test's folder, /Game/EntityMetaDataTests/<TestName>. */
	const FString& GetPackagePath() const
	{
		return PackagePath;
	}

	/**
	 * 8 hex digits made new for each run: for the names of objects that must differ from one run to the next in one editor session (a class
	 * a prefab of an earlier run generated can stay in memory under its name after its package is unloaded).
	 */
	const FString& GetRunId() const
	{
		return RunId;
	}

	UE_NONCOPYABLE(FScopedTestContentFolder);

private:
	FAutomationTestBase& Test;
	bool bCheckPackageTables = true;
	FString PackagePath;
	FString RunId;
	// The files of the packages under /Temp saved within the scope, full paths. Written by the package saved listener while the scope object,
	// declared const by the tests, is alive
	mutable TArray<FString> TempFilesSaved;
	FDelegateHandle PackageSavedHandle;
	// Destroyed after the destructor's body: the provider comes back once the test's content is gone
	FScopedSourceControlOff SourceControlOff;
};

} // namespace UE::EntityMetaData::Tests

namespace UE::EntityMetaData::Tests::Content
{

/**
 * The gym, made and saved in InFolder: every prefab of GymPrefabNames, the map GymMapName holding one instance per case (see the cases in
 * EntityMetaDataTestContent.cpp), and the map GymInlineMapName (the inline cases). With Entity.OneFilePerEntityEnabled on, the level root
 * of GymMapName and each instance it holds save their owned entities in packages of their own (the case entities and the entities each
 * instance holds); with Entity.OneFilePerPrefabEntityEnabled on, so do the prefabs' templates, except the nested prefab instance Inner of
 * Prefab_Nested and Prefab_MatNested, which stays in its prefab's package (a @todo_sg_metadata in MakeGym). GymInlineMapName keeps every
 * entity in the map package. The material cases (Case35 to Case42) are built only where the VerseContent plugin, which holds the test
 * meshes and materials, is enabled (HasGymMaterialCasePlugins; an info is added to InTest otherwise). Last, after the maps and every prefab
 * are saved, Prefab_LateChild gains a child and only that prefab (and its new child's package) is saved again (Case43). Saved with
 * UPackage::SavePackage (the prefabs), UEditorLoadingAndSavingUtils::SaveMap (the maps) and the save of the dirty packages of InFolder (the
 * entity packages): the caller turns source control off (FScopedTestContentFolder, the SceneGraph.EntityMetaData.BuildGym command). The
 * editor world is a new blank map afterwards. False, with errors added to InTest, when it cannot be made.
 */
ENTITYMETADATA_API bool MakeGym(FAutomationTestBase& InTest, const FString& InFolder);

/**
 * Whether the gym's material cases can be built in this project: the VerseContent plugin, holding the truck mesh and the test materials,
 * is enabled and holds the tests' content (EntityMetaDataTests/entity_metadata_nested_types.verse in its content folder). Adds nothing to a
 * test: MakeGym says when it skips them.
 */
ENTITYMETADATA_API bool HasGymMaterialCasePlugins();

/**
 * The gym of a test (MakeGym in InFolder) when the plugin it uses is enabled (VerseEngineAssets, for its shapes), and the file of its main
 * map; OutInlineMapFilename, when given, gets the file of its inline map (GymInlineMapName). False when the plugin is not enabled (an info:
 * the test has nothing to check) or the gym could not be made (errors: the test fails). The material cases need the VerseContent plugin
 * (HasGymMaterialCasePlugins): without it the gym is made without those cases.
 */
ENTITYMETADATA_API bool PrepareGym(FAutomationTestBase& InTest, const FString& InFolder, FString& OutMapFilename, FString* OutInlineMapFilename = nullptr);

} // namespace UE::EntityMetaData::Tests::Content

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
