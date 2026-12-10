// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Build.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Assets/AssetTypes.h"
#include "Assets/VerseMaterialReflection.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Entity.h"
#include "EntityClassMetaData.h"
#include "EntityMetaDataEnabledForTests.h"
#include "Tests/EntityMetaDataTestContentFolder.h"
#include "EntityMetaDataPackageScan.h"
#include "EntityMetaDataPackageWatcher.h"
#include "MetaData/Tests/EntityMetaDataTestHooks.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/Rules/EntityMetaDataRecordRules.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "EntityPrefab.h"
#include "EntityWorldMetaData.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IPluginManager.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Materials/MaterialInterface.h"
#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "MetaData/MeshComponentMetaData.h"
#include "MeshEntityComponent.h"
#include "Misc/PackageName.h"
#include "Misc/Guid.h"
#include "Misc/PackagePath.h"
#include "Misc/Paths.h"
#include "Misc/ScopedCVar.h"
#include "PackageTools.h"
#include "SolBuildResults.h"
#include "SolarisLoadCompilerModule.h"
#include "String/Find.h"
#include "Subsystems/SubsystemCollection.h"
#include "Tests/EnsureScope.h"
#include "UncontrolledChangelistsModule.h"
#include "UObject/OverridableManager.h"
#include "UObject/Package.h"
#include "UObject/PackageOffsetTableBuilder.h"
#include "UObject/PropertyVisitor.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"
#include "VerseVM/VVMNames.h"

/**
 * The two tiers of the entity metadata tests: every test registers its name under one of the two roots, with the flags of that tier.
 *
 * - Automatic tier: UE_ENTITY_METADATA_AUTOMATIC_TESTS ".<Area>.<Test>" with UE_ENTITY_METADATA_AUTOMATIC_TEST_FLAGS (EngineFilter).
 *   The automated test runs select tests by a part of their name ("SceneGraph.EditorWorkflows." among others) and run them with the
 *   standard filters, so every test of this tier runs in them. The tier is kept to about a minute when its tests run alone in one editor.
 * - Manual tier: UE_ENTITY_METADATA_MANUAL_TESTS ".<Area>.<Test>" with UE_ENTITY_METADATA_MANUAL_TEST_FLAGS (StressFilter).
 *   Manual only, because nothing slow may run in an automated process: these tests take from several seconds to minutes each (the
 *   combination matrix, Verse rebuilds, content built at test start). No automated run selects them: the root contains no part of a
 *   name an automated run filters on (no "SceneGraph." in particular), and the stress filter keeps them out of the standard filters,
 *   which runs selecting by name use. Run them from Tools > Test Automation with "All Tests" or "Stress Tests", or with
 *   "Automation SetFilter Stress; RunTests ManualOnly.EntityMetaData".
 *
 * Moving a test to the automatic tier: switch its root and its flags to the automatic ones. Only for a test that takes a few seconds
 * at most, and that needs no content outside its own folder (FScopedTestContentFolder) other than the submitted test assets
 * (/VerseContent/EntityMetaDataTests, Content::Assets). The one longer test of the tier is Gym.ReadersMatchLoading (about 21 s with
 * the tier run alone in one editor: about 9 s building the gym, 10 s of checks, 2 s removing its folder): every check that reads the gym
 * without changing it, on one gym.
 */
#define UE_ENTITY_METADATA_AUTOMATIC_TESTS "SceneGraph.EditorWorkflows.EntityMetaData"
#define UE_ENTITY_METADATA_AUTOMATIC_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
#define UE_ENTITY_METADATA_MANUAL_TESTS "ManualOnly.EntityMetaData"
#define UE_ENTITY_METADATA_MANUAL_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::StressFilter)

namespace UE::EntityMetaData::Tests
{

/** How the ensure an FExpectedEnsureScope expects reaches the log. */
enum class EExpectedEnsureReport : uint8
{
	/** The ensure fails on the scope's thread with a message containing InMessage: the scope captures it, nothing is logged. */
	Captured,
	/**
	 * The scope cannot capture the ensure, so it is logged: it fails on another thread (the capture is per thread), or it is an ensure()
	 * without a message (the capture matches the message; InMessage then names the ensure's condition, which its first logged line holds).
	 * The scope also declares the generic lines of a logged ensure as expected errors of the test.
	 */
	LoggedNotCapturable,
};

/**
 * The code run inside this scope is expected to fail an ensure whose message contains InMessage:
 * - on this thread, that ensure is captured (FEnsureScope): not logged, not reported;
 * - InMessage is declared as an expected error of InTest, any number of times;
 * - with EExpectedEnsureReport::LoggedNotCapturable, the generic lines of a logged ensure ("Ensure condition failed", "Handled ensure",
 *   the stack and callstack lines, empty lines) are declared too. Use it only where the ensure cannot be captured: an expected error lasts
 *   for the whole test, not the scope, so these lines also accept any other ensure the test fails, anywhere in it. Without it, any other
 *   ensure logged during the test fails the test;
 * - an attached debugger breaks on no ensure while the scope lives (core.EnsureBreakEnabled is process-wide: keep the scope to the call that
 *   fails the ensure).
 * An ensure fails once per editor session: the scope does not require the capture (GetCount tells whether this run met it); the test asserts
 * the guarded behavior instead.
 */
class FExpectedEnsureScope
{
public:
	FExpectedEnsureScope(FAutomationTestBase& InTest, const TCHAR* InMessage, EExpectedEnsureReport InReport = EExpectedEnsureReport::Captured)
		: NoDebuggerBreak(TEXT("core.EnsureBreakEnabled"), false, TEXT("FExpectedEnsureScope"))
		, Capture([Message = FString(InMessage)](const FEnsureHandlerArgs& InArgs) { return InArgs.Message != nullptr && FCString::Strstr(InArgs.Message, *Message) != nullptr; })
	{
		InTest.AddExpectedErrorPlain(InMessage, EAutomationExpectedErrorFlags::Contains, /*Occurrences: any*/ -1);
		if (InReport == EExpectedEnsureReport::LoggedNotCapturable)
		{
			InTest.AddExpectedErrorPlain(TEXT("Ensure condition failed"), EAutomationExpectedErrorFlags::Contains, -1);
			InTest.AddExpectedErrorPlain(TEXT("Handled ensure"), EAutomationExpectedErrorFlags::Contains, -1);
			// The line the engine logs before an ensure's stack, with its colon: an unrelated error that only contains the word is not accepted
			InTest.AddExpectedErrorPlain(TEXT("Stack:"), EAutomationExpectedErrorFlags::Contains, -1);
			InTest.AddExpectedErrorPlain(TEXT("[Callstack]"), EAutomationExpectedErrorFlags::Contains, -1);
			InTest.AddExpectedError(TEXT("^$"), EAutomationExpectedErrorFlags::Contains, -1);
		}
	}

	int32 GetCount() { return Capture.GetCount(); }

private:
	// Declared first: set before the capture, restored after it
	FScopedCVar<bool> NoDebuggerBreak;
	FEnsureScope Capture;
};

} // namespace UE::EntityMetaData::Tests

/**
 * Helpers shared by the entity metadata tests that load, edit and resave test content, and read what was saved: records and scanned stores.
 * The helpers that compose a store and read its composed metadata are in EntityMetaDataReadTestUtils.h.
 */
namespace UE::EntityMetaData::Tests::Utils
{

/** Whether the override system tracks InObject, which is what GetPropertyOverrideOperation needs to answer at all. */
inline bool IsTrackedByOverrideSystem(const UObject& InObject)
{
	// The override system's query surface is non-const throughout even where it only reads, so the cast buys a
	// const-correct signature for callers that hold a const object.
	UObject& MutableObject = const_cast<UObject&>(InObject);

	FOverridableManager& Manager = FOverridableManager::Get();
	return Manager.IsEnabled(&MutableObject) && Manager.GetOverriddenProperties(&MutableObject) != nullptr;
}

/**
 * The override system's operation on one top-level property of InObject, relative to InObject's archetype. None when InObject is not tracked.
 *
 * For an instanced subobject property this answers about the reference only: Replace means the subobject itself was replaced, while an
 * override of one of the subobject's own properties is recorded on the subobject, so that override has to be asked of the subobject.
 */
inline EOverriddenPropertyOperation GetPropertyOverrideOperation(const UObject& InObject, const FProperty& InProperty)
{
	if (!IsTrackedByOverrideSystem(InObject))
	{
		return EOverriddenPropertyOperation::None;
	}

	UObject& MutableObject = const_cast<UObject&>(InObject);
	const FPropertyVisitorPath Path{ FPropertyVisitorInfo(&InProperty) };
	return FOverridableManager::Get().GetOverriddenPropertyOperation(&MutableObject, Path);
}

/**
 * A component class of the ComponentTestSuite Verse module (EntityFrameworkTests plugin) by its Verse name, found at run time so that no
 * product module depends on a test plugin; null when it is not found (RequireComponentTestSuiteClass tells a plugin that is not enabled
 * from a class that is missing).
 */
inline UClass* FindComponentTestSuiteClass(const TCHAR* InVerseName);

/** Whether the EntityFrameworkTests plugin, which holds the ComponentTestSuite module and its Verse classes, is enabled in this project. */
inline bool IsComponentTestSuiteEnabled()
{
	return IPluginManager::Get().FindEnabledPlugin(TEXT("EntityFrameworkTests")).IsValid();
}

/**
 * The plugin that holds the tests' own submitted content: the test assets and Verse types in its content folder EntityMetaDataTests
 * (TestContentMarkerFile, next to them, tells a project whose plugin has that content from one whose plugin has not).
 */
inline constexpr const TCHAR* TestContentPlugin = TEXT("VerseContent");
inline constexpr const TCHAR* TestContentMarkerFile = TEXT("EntityMetaDataTests/entity_metadata_nested_types.verse");

/** Whether TestContentPlugin is enabled in this project and holds the tests' own content (TestContentMarkerFile). Adds nothing to a test. */
inline bool HasTestContent()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindEnabledPlugin(TestContentPlugin);
	return Plugin.IsValid() && FPaths::FileExists(Plugin->GetContentDir() / TestContentMarkerFile);
}

/**
 * For a test whose content (a class, an asset) comes from the plugin InPlugin: whether that plugin is enabled in this project, and for
 * TestContentPlugin, whether it holds the tests' own content (TestContentMarkerFile in its content folder). When not, the test has nothing
 * to check: an info says that InNotChecked is not checked. When it is, the test asserts its content is there (a missing class or asset is an
 * error, not a skip).
 */
inline bool IsTestPluginEnabled(FAutomationTestBase& InTest, const TCHAR* InPlugin, const TCHAR* InNotChecked)
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindEnabledPlugin(InPlugin);
	if (!Plugin.IsValid())
	{
		InTest.AddInfo(FString::Printf(TEXT("The %s plugin is not enabled in this project: %s not checked."), InPlugin, InNotChecked));
		return false;
	}
	if (FCString::Stricmp(InPlugin, TestContentPlugin) == 0 && !FPaths::FileExists(Plugin->GetContentDir() / TestContentMarkerFile))
	{
		InTest.AddInfo(FString::Printf(TEXT("The %s plugin holds no entity metadata test content (%s) in this project: %s not checked."), InPlugin, TestContentMarkerFile, InNotChecked));
		return false;
	}
	return true;
}

/**
 * A component class of the ComponentTestSuite Verse module by its Verse name (FindComponentTestSuiteClass), for a test that needs it.
 * bOutPluginEnabled: whether the EntityFrameworkTests plugin is enabled. When it is not, the test has nothing to check: an info says so and
 * null is returned. When it is and the class is not found (renamed, or not generated), an error is added to InTest, so that the test fails
 * rather than checks nothing.
 */
inline UClass* RequireComponentTestSuiteClass(FAutomationTestBase& InTest, const TCHAR* InVerseName, bool& bOutPluginEnabled)
{
	bOutPluginEnabled = IsComponentTestSuiteEnabled();
	if (!bOutPluginEnabled)
	{
		InTest.AddInfo(TEXT("The EntityFrameworkTests plugin is not enabled in this project: nothing to check."));
		return nullptr;
	}
	UClass* Class = FindComponentTestSuiteClass(InVerseName);
	if (Class == nullptr)
	{
		InTest.AddError(FString::Printf(TEXT("The EntityFrameworkTests plugin is enabled, but its Verse class '%s' (ComponentTestSuite) is not found"), InVerseName));
	}
	return Class;
}

/**
 * The property of InStruct whose Verse name is InName (the engine's Verse::Names::UEPropToVerseFName of its name), or null.
 *
 * It does not use the product's Rules::FindPropertyByVerseName, because the tests make content with this lookup and read it with the
 * product's, so a bug in the product's lookup cannot make the content and the reading agree.
 */
inline const FProperty* FindByVerseName(const UStruct* InStruct, FName InName)
{
	for (TFieldIterator<FProperty> It(InStruct); It; ++It)
	{
		if (::Verse::Names::UEPropToVerseFName(It->GetFName()) == InName)
		{
			return *It;
		}
	}
	return nullptr;
}


inline UClass* FindComponentTestSuiteClass(const TCHAR* InVerseName)
{
	const FString Suffix = FString(TEXT("_")) + InVerseName;
	for (TObjectIterator<UClass> It; It; ++It)
	{
		if (!It->HasAnyClassFlags(CLASS_NewerVersionExists) && It->GetOutermost()->GetName() == TEXT("/EntityFrameworkTests/_Verse/VNI/ComponentTestSuite") && (It->GetName() == InVerseName || It->GetName().EndsWith(Suffix)))
		{
			return *It;
		}
	}
	return nullptr;
}

/**
 * Whether a mesh component class still stands for a mesh asset on disk. A test that copies, renames or deletes mesh assets leaves the
 * generated class of a deleted copy alive in memory until Verse rebuilds; tests picking "another mesh class" skip such classes, whose
 * asset loading cannot find.
 */
inline bool IsMeshClassAssetOnDisk(const UClass& InMeshClass)
{
	const verse::mesh_component* Defaults = Cast<verse::mesh_component>(InMeshClass.GetDefaultObject(false));
	const UObject* Asset = Defaults != nullptr ? Defaults->GetUEAsset() : nullptr;
	return Asset != nullptr && FPackageName::DoesPackageExist(Asset->GetOutermost()->GetName());
}

/** Every entity of a store, in slot order; a copy, so a test may change the store while walking it. */
inline TArray<UE::EntityMetaData::FEntityMetaDataId> GetAllEntityIds(const UE::EntityMetaData::FEntityMetaDataStore& InStore)
{
	TArray<UE::EntityMetaData::FEntityMetaDataId> Ids;
	InStore.ForEachEntity([&Ids](UE::EntityMetaData::FEntityMetaDataId Id)
	{
		Ids.Add(Id);
	});
	return Ids;
}

/**
 * The values of a mesh component as text, every field but MeshAsset (a live component's values have none, ReadLiveMeshComponentValues): what
 * the tests compare the metadata with a live component on.
 */
inline FString MeshValuesText(const FEntityMetaDataMeshComponentValues& InValues)
{
	FEntityMetaDataMeshComponentValues WithoutAsset = InValues;
	WithoutAsset.MeshAsset.Reset();
	FString Text;
	FEntityMetaDataMeshComponentValues::StaticStruct()->ExportText(Text, &WithoutAsset, nullptr, nullptr, PPF_None, nullptr);
	return Text;
}

/** The first root of a store: for a class template store, its class default object. Unset when the store is empty. */
inline UE::EntityMetaData::FEntityMetaDataId FindFirstRoot(const UE::EntityMetaData::FEntityMetaDataStore& InStore)
{
	UE::EntityMetaData::FEntityMetaDataId First;
	InStore.ForEachRoot([&First](UE::EntityMetaData::FEntityMetaDataId Root)
	{
		if (!First.IsSet())
		{
			First = Root;
		}
	});
	return First;
}

/** The first mesh component of an entity, or null. */
inline verse::mesh_component* FindMeshComponent(const verse::entity& InEntity)
{
	for (TNonNullPtr<verse::component> Component : InEntity.GetComponents())
	{
		if (verse::mesh_component* Mesh = Cast<verse::mesh_component>(static_cast<verse::component*>(Component)))
		{
			return Mesh;
		}
	}
	return nullptr;
}

/** The prefab a class was generated by, or null when it is not a prefab class. */
inline UEntityPrefab* GetPrefab(const UClass* InClass)
{
	return InClass != nullptr ? Cast<UEntityPrefab>(InClass->ClassGeneratedBy) : nullptr;
}

/**
 * Applies what the metadata deferred to the next tick of the core ticker (a save or a deletion the world store could not take when it was
 * told, a class drop made while the metadata was in use), which is ticked here as the editor's next frame would (as engine tests pump it
 * directly). Saves reach the watchers at the end of the save, without a tick; deletions stay unconfirmed until this tick, which notifies
 * them from what is on disk.
 */
inline void NotifyPendingPackageChanges()
{
	FTSTicker::GetCoreTicker().Tick(0.0f);
}

/**
 * False, with a warning on InTest that it did not run, when the uncontrolled changelists are off (SourceControlPreferences
 * bEnableUncontrolledChangelists, on by default). The editor's save counts every package it saves in /Temp as saved without a checkout,
 * and, with the uncontrolled changelists off, lists such packages in a modal dialog at the end of the save (FScopedSaveOutput), which an
 * unattended run waits on forever. A map never saved whose entities save their owned entities in packages of their own has those packages
 * in /Temp until the map is saved, so a test that saves them through the editor calls this first.
 */
inline bool RequireUncontrolledChangelists(FAutomationTestBase& InTest)
{
	if (FUncontrolledChangelistsModule::Get().IsEnabled())
	{
		return true;
	}
	InTest.AddWarning(TEXT("Not run: the uncontrolled changelists are off (SourceControlPreferences bEnableUncontrolledChangelists), so saving the test's /Temp packages through the editor would open a modal dialog."));
	return false;
}

/**
 * Saves a prefab the way the metadata tests do: compiles it first when bInCompile is true, saves its package through the editor
 * (UEditorLoadingAndSavingUtils::SavePackages), then saves every external package of the package's objects (UPackage::GetExternalPackages:
 * the template entities the prefab saves in packages of their own, and their removal placeholders), dirty or not, and notifies what the
 * metadata's package watchers still hold (NotifyPendingPackageChanges). False when a package could not be saved.
 *
 * It saves every external package, dirty or not, because the tests edit template values directly (SetCastShadow and the like), which marks no package
 * dirty. This is more than the editor's prefab save, which writes the prefab's package only (UAssetDefinition_EntityPrefab does not ask for
 * its external packages).
 *
 * The save compiles the prefab again (UEntityPrefab::PreSaveRoot), which reinstances its class default object and every placed entity, so
 * a pointer a test holds into either is not valid after it: what the test needs is found again after each save. The class metadata's package
 * watcher drops the prefab's cached classes when the save ends.
 *
 * The save's compile is the only one by default: a compile before it gives the same package and costs one more reinstancing of the class
 * default object and every placed entity. bInCompile true compiles before the save too.
 */
inline bool SavePrefab(UEntityPrefab& InOutPrefab, bool bInCompile = false)
{
	if (bInCompile)
	{
		FKismetEditorUtilities::CompileBlueprint(&InOutPrefab, EBlueprintCompileOptions::SkipSave);
	}
	UPackage* Package = InOutPrefab.GetPackage();
	bool bSaved = UEditorLoadingAndSavingUtils::SavePackages({ Package }, /*bOnlyDirty*/ false);
	if (bSaved)
	{
		// Listed after the save: the save's compile replaces the template entities
		const TArray<UPackage*> Externals = Package->GetExternalPackages();
		bSaved = Externals.IsEmpty() || UEditorLoadingAndSavingUtils::SavePackages(Externals, /*bOnlyDirty*/ false);
	}
	NotifyPendingPackageChanges();
	return bSaved;
}

/**
 * Registers on InTest the errors loading logs for a prefab whose template saves its owned entities in packages of their own, so that they
 * are ignored rather than required: loading the prefab's package from disk logs "Failed import for entity <template entity package>" (and
 * "Failed import for OverrideRemovePlaceholder" for a removal placeholder) once per template entity package, then loads every template
 * entity with its saved values. Not something a test caused, and whether it is logged depends on which packages the test loads first.
 * @todo_sg_metadata drop once loading a prefab whose template entities are in packages of their own stops logging these errors
 */
inline void ExpectTemplateEntityImportErrors(FAutomationTestBase& InTest)
{
	InTest.AddExpectedMessagePlain(TEXT("Failed import for entity"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, /*Occurrences*/ -1);
	InTest.AddExpectedMessagePlain(TEXT("Failed import for OverrideRemovePlaceholder"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, /*Occurrences*/ -1);
}

/**
 * Registers on InTest the warnings a save logs when the file it replaces is briefly held by another process: a move of the save (seen:
 * the package file moved out of the way to a temporary file) fails on a sharing violation, is retried, and then succeeds ("MoveFile was
 * unable to move", then "MoveFile recovered during retry").
 * Whether and how often this happens depends on the machine, not on the test, so any number of them is accepted.
 */
inline void ExpectSaveMoveFileRetries(FAutomationTestBase& InTest)
{
	InTest.AddExpectedMessagePlain(TEXT("MoveFile was unable to move"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, /*Occurrences*/ -1);
	InTest.AddExpectedMessagePlain(TEXT("MoveFile recovered during retry"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, /*Occurrences*/ -1);
}

/**
 * Registers on InTest the warnings building the gym logs (UE::EntityMetaData::Tests::Content::MakeGym). The gym saves its map with the
 * instances before the prefabs they are placed from, then the prefabs one at a time: until a prefab is saved with its records, the
 * store's compose after each save reports the instances of that prefab, and of the prefabs deriving from it, not usable
 * (BaseUnavailable, with RecordMissing for an entity that has no record of its own). Thousands of them, whose number follows the gym's
 * content and the order of its saves, so any number is accepted; a test that checks BaseUnavailable itself asserts the issue on the
 * entities it reads. The gym saves hundreds of packages, so the retries of ExpectSaveMoveFileRetries are accepted too.
 */
inline void ExpectGymBuildWarnings(FAutomationTestBase& InTest)
{
	InTest.AddExpectedMessagePlain(TEXT("is not usable: BaseUnavailable"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, /*Occurrences*/ -1);
	ExpectSaveMoveFileRetries(InTest);
}

/** The component of InEntity named InName, or null. */
inline verse::component* FindComponentNamed(const verse::entity& InEntity, FName InName)
{
	for (TNonNullPtr<verse::component> Component : InEntity.GetComponents())
	{
		if (Component->GetFName() == InName)
		{
			return Component.Get();
		}
	}
	return nullptr;
}

/**
 * Adds a component of InClass named InName to InOutEntity, as code that names its component does (the editor names components itself).
 * Null when the component could not be added or took another name.
 */
inline verse::component* AddComponentNamed(UClass* InClass, FName InName, verse::entity& InOutEntity)
{
	verse::component* Component = NewObject<verse::component>(&InOutEntity, InClass, InName, RF_Transactional | InOutEntity.GetMaskedFlags(RF_Public | RF_ArchetypeObject));
	return UE::SceneGraphAPI::AddComponent(&InOutEntity, Component) && Component->GetFName() == InName ? Component : nullptr;
}


/** Whether the long package name InName is InRoot or below the folder InRoot names. */
inline bool IsPackageNameUnder(FStringView InName, FStringView InRoot)
{
	return InName.StartsWith(InRoot, ESearchCase::IgnoreCase) && (InName.Len() == InRoot.Len() || InName[InRoot.Len()] == TEXT('/'));
}

/**
 * Whether a test owns InPackage, given InRoots, the long package names of the packages and folders the test created: InPackage is one of them
 * or below one, or an external package (one file per entity or actor) of one of them, which the engine places under the mount point's
 * external objects and external actors folders (FExternalPackageHelper::GetExternalObjectsPath, ULevel::GetExternalActorsPath).
 */
inline bool IsOwnedTestPackage(const UPackage& InPackage, TConstArrayView<FString> InRoots)
{
	const FString Name = InPackage.GetName();
	for (const FString& Root : InRoots)
	{
		if (IsPackageNameUnder(Name, Root))
		{
			return true;
		}
		FString MountPoint;
		FString PackagePath;
		FString ShortName;
		if (FPackageName::SplitLongPackageName(Root, MountPoint, PackagePath, ShortName))
		{
			for (const TCHAR* ExternalFolder : { FPackagePath::GetExternalObjectsFolderName(), FPackagePath::GetExternalActorsFolderName() })
			{
				if (IsPackageNameUnder(Name, FString::Printf(TEXT("%s%s/%s%s"), *MountPoint, ExternalFolder, *PackagePath, *ShortName)))
				{
					return true;
				}
			}
		}
	}
	return false;
}

/**
 * Saves the dirty packages a test owns (IsOwnedTestPackage; InRoots: the packages and folders it created) the way
 * UEditorLoadingAndSavingUtils::SaveDirtyPackages saves dirty packages -- the dirty world packages and their external packages when
 * bInSaveMapPackages, then the dirty content packages, in the same order but in three saves (see the body) -- and nothing else: a fixture or another test's package left dirty in memory is never
 * written. True when every package saved, or there was none to save.
 */
inline bool SaveOwnedDirtyPackages(TConstArrayView<FString> InRoots, bool bInSaveMapPackages)
{
	// Collected first: a prefab compile leaves the packages it replaced in memory, still dirty, until a garbage collection, and the dirty
	// package lists below would hand them to the save, which fails on them
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	const auto IsNotOwned = [InRoots](UPackage* Package)
	{
		return !IsOwnedTestPackage(*Package, InRoots);
	};
	// Three saves, each with a list made just before it, where UEditorLoadingAndSavingUtils::SaveDirtyPackages makes one list for all three.
	// The engine's list holds raw pointers, and the save of a world also saves the world's external packages (SaveExternalPackages, called
	// from the world's save in FileHelpers.cpp), deleting and garbage collecting those it finds empty: the package of an entity that went back
	// to being saved inline, for one. An external package listed next to its world can so be destroyed by the world's save and then read by
	// the loop that listed it (InternalPromptForCheckoutAndSave), which crashes the editor
	const auto ListDirtyPackages = [&IsNotOwned, bInSaveMapPackages](TArray<UPackage*>& OutPackages)
	{
		if (bInSaveMapPackages)
		{
			FEditorFileUtils::GetDirtyWorldPackages(OutPackages, IsNotOwned);
		}
		FEditorFileUtils::GetDirtyContentPackages(OutPackages, IsNotOwned);
	};

	// The empty packages: the save deletes their files and unloads them, as it does first for a list that holds them
	TArray<UPackage*> EmptyPackages;
	ListDirtyPackages(EmptyPackages);
	EmptyPackages.RemoveAll([](UPackage* Package)
	{
		return !UPackage::IsEmptyPackage(Package);
	});
	bool bSaved = UEditorLoadingAndSavingUtils::SavePackages(EmptyPackages, /*bOnlyDirty*/ true);

	// The packages that hold a world, each with the external packages its save writes or deletes
	TArray<UPackage*> WorldPackages;
	if (bInSaveMapPackages)
	{
		FEditorFileUtils::GetDirtyWorldPackages(WorldPackages, IsNotOwned);
		WorldPackages.RemoveAll([](UPackage* Package)
		{
			return UWorld::FindWorldInPackage(Package) == nullptr;
		});
	}
	bSaved = UEditorLoadingAndSavingUtils::SavePackages(WorldPackages, /*bOnlyDirty*/ true) && bSaved;

	// The packages the worlds' saves left in memory and dirty
	TArray<UPackage*> Packages;
	ListDirtyPackages(Packages);
	return UEditorLoadingAndSavingUtils::SavePackages(Packages, /*bOnlyDirty*/ true) && bSaved;
}

/**
 * Checks every package file below InFolderOnDisk as ManualOnly.EntityMetaData.PackageTables checks the test content: every reference an
 * entity metadata record holds is in its package's own tables. Each absence is an error added to InTest. Returns the number of records
 * checked. Defined with that test (EntityMetaDataGymReadersTest.cpp).
 */
int32 CheckPackageTablesUnder(FAutomationTestBase& InTest, const FString& InFolderOnDisk);

/**
 * The names of the console variables the tests set or read, one constant per name. Each variable is registered by the module that reads
 * it: save.PackageOffsetTableEnabled by CoreUObject, the Entity.* ones by the Entity module, the SceneGraph.EntityMetaData.* ones by the
 * EntityMetaData module, the Verse.Material.* ones by the VerseAssets module.
 */
namespace SettingNames
{
	inline constexpr const TCHAR* PackageOffsetTable = TEXT("save.PackageOffsetTableEnabled");
	inline constexpr const TCHAR* PackageStructuredMetadata = TEXT("Entity.PackageStructuredMetadataEnabled");
	inline constexpr const TCHAR* OneFilePerEntity = TEXT("Entity.OneFilePerEntityEnabled");
	inline constexpr const TCHAR* OneFilePerPrefabEntity = TEXT("Entity.OneFilePerPrefabEntityEnabled");
	inline constexpr const TCHAR* MetaDataEnabled = TEXT("SceneGraph.EntityMetaData.Enabled");
	inline constexpr const TCHAR* DontLoadExternalEntities = TEXT("SceneGraph.EntityMetaData.DontLoadExternalEntities");
	inline constexpr const TCHAR* InitMIDOnServer = TEXT("Verse.Material.InitMIDOnServer");
	inline constexpr const TCHAR* SetInternalMaterialParamsOnServer = TEXT("Verse.Material.SetInternalMaterialParamsOnServer");
	inline constexpr const TCHAR* PreserveColorAlpha = TEXT("Verse.Material.PreserveColorAlpha");
}

/**
 * Sets a bool console variable for the scope, restoring it after, value and priority. Variable is null when it does not exist. The value
 * is set with code priority; a value set with a higher priority (from the console) is left alone, no Set is attempted since it would be
 * ignored yet still recorded at code priority. bApplied says whether the variable exists and holds the value.
 * Known limit: a value someone else sets with code priority during the scope is dropped at its end when the scope started below code
 * priority (code priority holds a single value).
 */
struct FScopedBoolCVar
{
	IConsoleVariable* Variable = nullptr;
	const TCHAR* Name = nullptr;
	bool bPrevious = false;
	EConsoleVariableFlags PreviousSetBy = ECVF_SetByConstructor;
	bool bApplied = false;

	FScopedBoolCVar(const TCHAR* InName, bool bInValue)
		: Name(InName)
	{
		Variable = IConsoleManager::Get().FindConsoleVariable(Name);
		if (Variable != nullptr)
		{
			bPrevious = Variable->GetBool();
			PreviousSetBy = (EConsoleVariableFlags)(Variable->GetFlags() & ECVF_SetByMask);
			if (PreviousSetBy <= ECVF_SetByCode)
			{
				Variable->Set(bInValue, ECVF_SetByCode);
			}
			bApplied = Variable->GetBool() == bInValue;
		}
	}

	/** bApplied, adding an error to InTest naming the variable when it is false. */
	bool CheckApplied(FAutomationTestBase& InTest) const
	{
		if (Variable == nullptr)
		{
			InTest.AddError(FString::Printf(TEXT("The console variable '%s' does not exist"), Name));
		}
		else if (!bApplied)
		{
			InTest.AddError(FString::Printf(TEXT("The console variable '%s' could not be set: it was set with a higher priority (from the console?)"), Name));
		}
		return bApplied;
	}

	~FScopedBoolCVar()
	{
		if (Variable == nullptr)
		{
			return;
		}

		if (PreviousSetBy < ECVF_SetByCode)
		{
			// Removing the code priority value gives the variable back the value and priority of the highest one remaining
			Variable->Unset(ECVF_SetByCode);

			// A variable without priority history (a delegated one) ignores Unset: put the value back at code priority instead
			if ((Variable->GetFlags() & ECVF_SetByMask) == ECVF_SetByCode)
			{
				Variable->Set(bPrevious, ECVF_SetByCode);
			}
		}
		else if (PreviousSetBy == ECVF_SetByCode)
		{
			// Code priority holds a single value, which the Set above replaced: put it back
			Variable->Set(bPrevious, ECVF_SetByCode);
		}
	}

	UE_NONCOPYABLE(FScopedBoolCVar);
};

/**
 * The value a Verse color (InColorProperty, a property of a material wrapper class) reaches a material instance with, over InParent: the color
 * with alpha 1, or with InParent's alpha for InParameterName when the color's content keeps the material's alpha
 * (verse::MaterialReflection::ShouldPreserveColorAlpha with Verse.Material.PreserveColorAlpha on; KEB_VerseColorReachesMIDOpaque).
 */
inline FLinearColor GetVerseColorOnMaterial(FLinearColor InColor, const FProperty* InColorProperty, const UMaterialInterface* InParent, FName InParameterName)
{
	const IConsoleVariable* PreserveAlpha = IConsoleManager::Get().FindConsoleVariable(SettingNames::PreserveColorAlpha);
	FLinearColor ParentColor;
	if (PreserveAlpha != nullptr && PreserveAlpha->GetBool() && InColorProperty != nullptr && verse::MaterialReflection::ShouldPreserveColorAlpha(InColorProperty) && InParent != nullptr && InParent->GetVectorParameterValue(FHashedMaterialParameterInfo(InParameterName), ParentColor))
	{
		InColor.A = ParentColor.A;
	}
	return InColor;
}

/**
 * Entity metadata enabled for the test's duration (SceneGraph.EntityMetaData.Enabled, off by default, set at code priority and restored
 * after). UEntityClassMetaData and the UEntityWorldMetaData of the editor worlds exist only while it is on: setting the variable creates
 * them, the open editor world's store read at once, and restoring it removes them (UE::EntityMetaData::OnEnabledChanged). A world loaded
 * or created during the test gets its world metadata from the variable. The subsystems made on top of the world metadata follow the same
 * event: created after it, removed before it.
 * A map opened during the test also loads its external entities (SceneGraph.EntityMetaData.DontLoadExternalEntities off), so the tests can
 * compare the metadata with what loading creates.
 */
struct FScopedMetaDataEnabled
{
	FScopedBoolCVar Enabled;
	FScopedBoolCVar DontLoadExternalEntities;

	FScopedMetaDataEnabled()
		: Enabled(SettingNames::MetaDataEnabled, true)
		, DontLoadExternalEntities(SettingNames::DontLoadExternalEntities, false)
	{
	}

	bool CheckApplied(FAutomationTestBase& InTest) const
	{
		const bool bEnabled = Enabled.CheckApplied(InTest);
		return DontLoadExternalEntities.CheckApplied(InTest) && bEnabled;
	}

	UE_NONCOPYABLE(FScopedMetaDataEnabled);
};

/**
 * The settings every test that saves entity metadata content runs with, whatever the command line gives, each restored at the end of the
 * test: the package offset table, which locates the structured metadata in a package and without which no record is saved
 * (save.PackageOffsetTableEnabled); entity metadata itself, which saving an entity writes only when enabled
 * (Entity.PackageStructuredMetadataEnabled); one file per entity, for instances and for prefabs (Entity.OneFilePerEntityEnabled,
 * Entity.OneFilePerPrefabEntityEnabled); and Verse material wrappers building their MID when nothing can render, as under -nullrhi
 * (Verse.Material.InitMIDOnServer, Verse.Material.SetInternalMaterialParamsOnServer). Declared by UE_ENTITY_METADATA_SAVING_TEST_SETTINGS.
 * A test whose results were measured with one file per entity off, or with the Verse material wrappers left as they are by default (no
 * MID without rendering), says so with bOneFilePerEntity / bVerseMaterialsWithoutRendering false
 * (UE_ENTITY_METADATA_SAVING_TEST_SETTINGS_WITH): those settings are then set off for its duration rather than left to the command line.
 * Entity metadata is enabled too (FScopedMetaDataEnabled), for the tests that read what they saved.
 */
struct FScopedSavingTestSettings
{
	FScopedMetaDataEnabled MetaDataEnabled;
	FScopedBoolCVar OffsetTable;
	FScopedBoolCVar PackageStructuredMetadata;
	FScopedBoolCVar OneFilePerEntity;
	FScopedBoolCVar OneFilePerPrefabEntity;
	FScopedBoolCVar InitMIDOnServer;
	FScopedBoolCVar SetInternalMaterialParamsOnServer;

	explicit FScopedSavingTestSettings(bool bInOneFilePerEntity = true, bool bInVerseMaterialsWithoutRendering = true)
		: OffsetTable(SettingNames::PackageOffsetTable, true)
		, PackageStructuredMetadata(SettingNames::PackageStructuredMetadata, true)
		, OneFilePerEntity(SettingNames::OneFilePerEntity, bInOneFilePerEntity)
		, OneFilePerPrefabEntity(SettingNames::OneFilePerPrefabEntity, bInOneFilePerEntity)
		, InitMIDOnServer(SettingNames::InitMIDOnServer, bInVerseMaterialsWithoutRendering)
		, SetInternalMaterialParamsOnServer(SettingNames::SetInternalMaterialParamsOnServer, bInVerseMaterialsWithoutRendering)
	{
	}

	/** Whether every setting is in effect; each one that is not adds an error to InTest naming it (FScopedBoolCVar::CheckApplied). */
	bool AreApplied(FAutomationTestBase& InTest) const
	{
		bool bAll = MetaDataEnabled.CheckApplied(InTest);
		for (const FScopedBoolCVar* Setting : { &OffsetTable, &PackageStructuredMetadata, &OneFilePerEntity, &OneFilePerPrefabEntity, &InitMIDOnServer, &SetInternalMaterialParamsOnServer })
		{
			bAll &= Setting->CheckApplied(InTest);
		}
		return bAll;
	}
};

/** Whether the record says its entity was created at its level (FEntityMetaDataSavedRecord::bCreatedAtThisLevel); false for no record. */
inline bool IsCreatedAtThisLevel(const FEntityMetaDataSavedRecord* InRecord)
{
	return InRecord != nullptr && InRecord->bCreatedAtThisLevel;
}

/**
 * An edit made the way the details panel makes one: UObject::PreEditChange with the property chain InPropertyChain (the object's own
 * property first, then each member down to the edited one), the change, then UObject::PostEditChangeChainProperty with a ValueSet event.
 *
 * Why the object's edit notifications rather than the override manager's alone: they run the object's own PreEditChange /
 * PostEditChangeProperty, and broadcast the engine's property change delegates, which FOverridableManager (the override it records), the
 * property bag repository and the initialized-value state of the property listen to, as for an edit in the details panel
 * (UE::SceneGraphUtil::SetOwnedEntitiesAsExternalFiles makes its edit the same way).
 *
 * Example: { ColorProperty, RProperty } edits the R member of a material wrapper's color parameter: the override is recorded on R only.
 */
inline void EditLikeDetailsPanel(TConstArrayView<const FProperty*> InPropertyChain, TFunctionRef<void()> InChange, UObject& InOutObject)
{
	check(!InPropertyChain.IsEmpty());
	FEditPropertyChain Chain;
	for (const FProperty* Property : InPropertyChain)
	{
		Chain.AddTail(const_cast<FProperty*>(Property));
	}
	Chain.SetActiveMemberPropertyNode(const_cast<FProperty*>(InPropertyChain[0]));
	Chain.SetActivePropertyNode(const_cast<FProperty*>(InPropertyChain.Last()));
	InOutObject.PreEditChange(Chain);
	InChange();
	FPropertyChangedEvent Event(const_cast<FProperty*>(InPropertyChain.Last()), EPropertyChangeType::ValueSet);
	Event.SetActiveMemberProperty(const_cast<FProperty*>(InPropertyChain[0]));
	FPropertyChangedChainEvent ChainEvent(Chain, Event);
	InOutObject.PostEditChangeChainProperty(ChainEvent);
}

/** EditLikeDetailsPanel for a property of the object itself (not a member of one of its struct properties). */
inline void EditLikeDetailsPanel(const FProperty& InProperty, TFunctionRef<void()> InChange, UObject& InOutObject)
{
	EditLikeDetailsPanel(TConstArrayView<const FProperty*>({ &InProperty }), InChange, InOutObject);
}

/**
 * The asset path property of a Verse asset wrapper (UE::EntityMetaData::Generated::GetAssetPathFieldName): the one path its package saves.
 * The tests read and write it through the property rather than through the wrapper's members, as property importers and tools do.
 */
inline const FSoftObjectProperty* FindWrapperAssetPathProperty()
{
	return CastField<FSoftObjectProperty>(UVerseAssetPtr::StaticClass()->FindPropertyByName(UE::EntityMetaData::Generated::GetAssetPathFieldName()));
}

/** The asset path InWrapper holds in its asset path property (FindWrapperAssetPathProperty), without bringing the wrapper up to date; null when it holds none. */
inline FSoftObjectPath GetWrapperAssetPath(const UVerseAssetPtr& InWrapper)
{
	const FSoftObjectProperty* Property = FindWrapperAssetPathProperty();
	return Property != nullptr ? Property->GetPropertyValue_InContainer(&InWrapper).ToSoftObjectPath() : FSoftObjectPath();
}

/**
 * Writes InPath in the asset path property of InOutWrapper (FindWrapperAssetPathProperty) and nothing else: no override is recorded, and
 * nothing the wrapper derives from its path follows until the wrapper is next read. For a test that needs a path its package does not save;
 * a test that assigns or clears a path as code does calls UVerseAssetPtr::SetAssetPath. False when the property is not found.
 */
inline bool WriteWrapperAssetPathProperty(const FSoftObjectPath& InPath, UVerseAssetPtr& InOutWrapper)
{
	const FSoftObjectProperty* Property = FindWrapperAssetPathProperty();
	if (Property == nullptr)
	{
		return false;
	}
	Property->SetPropertyValue_InContainer(&InOutWrapper, FSoftObjectPtr(InPath));
	return true;
}

/**
 * What a test that runs several steps in one editor session resets between two of them (ResetSessionForNextStep), so that the next step
 * starts as a new editor process would: with none of the test's packages or classes in memory, the asset registry up to date with the files
 * changed on disk, and the class metadata read again.
 * - PackageRoots: the long package names of the test's packages and folders (IsOwnedTestPackage: their external packages included);
 * - ClassNameTokens: text that the name of every class the test's packages generate contains (prefab classes), to check none is left;
 * - RescanPaths: the folders whose files the test changed on disk outside the editor (deleted, overwritten), rescanned by the asset registry.
 */
struct FSessionResetSpec
{
	TArray<FString> PackageRoots;
	TArray<FString> ClassNameTokens;
	TArray<FString> RescanPaths;
};

/**
 * Resets the editor session between two steps of a single-session test (FSessionResetSpec): the editor world replaced by a new blank map
 * (nothing saved; the world references the test's packages), every package of the test unloaded (dirty ones too: a new process would not
 * have them; the unload collects garbage), then the asset registry rescans InSpec.RescanPaths and the class metadata is reset. A package of the
 * test or a class named with one of InSpec.ClassNameTokens still in memory afterwards is an error added to InTest (a leftover changes what the
 * next step loads). InLabel names the boundary in the log. True when nothing was left.
 * The minimal reset that gives every multi-process probe's observations in one session (found by leaving out one step at a time): without
 * the blank map the test's packages stay referenced; without the unload, the class metadata reset or the rescan, the observations differ.
 * Resetting the transaction buffer and further garbage collections changed nothing, and are not done.
 */
inline bool ResetSessionForNextStep(FAutomationTestBase& InTest, const FSessionResetSpec& InSpec, const TCHAR* InLabel)
{
	UEditorLoadingAndSavingUtils::NewBlankMap(/*bSaveExistingMap*/ false);
	TArray<UPackage*> ToUnload;
	for (TObjectIterator<UPackage> It; It; ++It)
	{
		if (IsOwnedTestPackage(**It, InSpec.PackageRoots))
		{
			It->SetDirtyFlag(false);
			ToUnload.Add(*It);
		}
	}
	FText UnloadError;
	if (!ToUnload.IsEmpty() && !UPackageTools::UnloadPackages(ToUnload, UnloadError, /*bUnloadDirtyPackages*/ true))
	{
		InTest.AddError(FString::Printf(TEXT("%s: the test's packages did not unload: %s"), InLabel, *UnloadError.ToString()));
	}
	ToUnload.Reset();

	TArray<FString> Left;
	for (TObjectIterator<UPackage> It; It; ++It)
	{
		if (IsOwnedTestPackage(**It, InSpec.PackageRoots))
		{
			Left.Add(It->GetName());
		}
	}
	for (TObjectIterator<UClass> It; It; ++It)
	{
		const FString Name = It->GetName();
		for (const FString& Token : InSpec.ClassNameTokens)
		{
			if (Name.Contains(Token, ESearchCase::CaseSensitive))
			{
				Left.Add(It->GetPathName());
				break;
			}
		}
	}
	if (!InSpec.RescanPaths.IsEmpty())
	{
		IAssetRegistry::GetChecked().ScanPathsSynchronous(InSpec.RescanPaths, /*bForceRescan*/ true);
	}
	if (UEntityClassMetaData* ClassMetaData = UEntityClassMetaData::Get())
	{
		ClassMetaData->Reset();
	}
	UE_LOGF(LogTemp, Display, "[SessionReset] %ls: %d package(s) or class(es) of the test left in memory%ls%ls", InLabel, Left.Num(), Left.IsEmpty() ? TEXT("") : TEXT(": "), *FString::Join(Left, TEXT(", ")));
	if (!Left.IsEmpty())
	{
		InTest.AddError(FString::Printf(TEXT("%s: still in memory after the reset: %s"), InLabel, *FString::Join(Left, TEXT(", "))));
	}
	return Left.IsEmpty();
}

/**
 * Builds Verse in the session (all of it, as Build Verse Code does) after InChangedFile was written, changed or deleted on disk, as a new
 * editor process would compile it at startup: the file and its folder are rescanned first, since the compiler takes its file list from the
 * asset registry. Also how a mesh asset's generated class is regenerated after the asset was saved (KEB_MeshAssetChangeNeedsClassRegeneration).
 * An error is added to InTest when the build fails or is held back.
 */
inline bool BuildVerseAsNewSession(FAutomationTestBase& InTest, const FString& InChangedFile)
{
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	AssetRegistry.ScanFilesSynchronous({ InChangedFile }, /*bForceRescan*/ true);
	FString FolderPackagePath;
	if (FPackageName::TryConvertFilenameToLongPackageName(FPaths::GetPath(InChangedFile), FolderPackagePath))
	{
		AssetRegistry.ScanPathsSynchronous({ FolderPackagePath }, /*bForceRescan*/ true);
	}
	ISolarisLoadCompilerModule::FBuildParams Params;
	Params.BuildMode = ISolarisLoadCompilerModule::EBuildMode::All;
	const TSharedPtr<FSolBuildResults> Results = ISolarisLoadCompilerModule::Get().RequestRebuild(Params);
	const bool bBuilt = Results.IsValid() && Results->bSuccess && !Results->HasBuildFailures();
	UE_LOGF(LogTemp, Display, "[SessionReset] Verse build after '%ls' (%ls on disk): %ls", *InChangedFile, IFileManager::Get().FileExists(*InChangedFile) ? TEXT("present") : TEXT("absent"), bBuilt ? TEXT("built") : (Results.IsValid() ? TEXT("build failures") : TEXT("not built (held back)")));
	if (!bBuilt)
	{
		InTest.AddError(FString::Printf(TEXT("Verse did not build after '%s' changed"), *InChangedFile));
	}
	return bBuilt;
}

/**
 * The live class (not reinstanced away: no CLASS_NewerVersionExists) named "<Folder>-InName", the name Verse gives a class of a content
 * subfolder of a plugin ("<Folder>" being that subfolder's path with '-' for '/'), or, with bInExactNameToo, named InName itself; null when
 * there is none. Names are compared ignoring case, as FString compares them, and in place (FNameBuilder): no string is built per class. The
 * class found is kept for each name and given again while it is alive, live and so named, so that every class is scanned only on the first
 * call for a name and after that name's class was reinstanced or collected. Game thread only.
 */
inline UClass* FindLiveVerseClass(FStringView InName, bool bInExactNameToo = false)
{
	check(IsInGameThread());
	auto IsLiveAndNamed = [InName, bInExactNameToo](const UClass& InClass)
	{
		if (InClass.HasAnyClassFlags(CLASS_NewerVersionExists))
		{
			return false;
		}
		const FNameBuilder Name(InClass.GetFName());
		const FStringView View = Name.ToView();
		if (bInExactNameToo && View.Equals(InName, ESearchCase::IgnoreCase))
		{
			return true;
		}
		return View.Len() > InName.Len() && View.EndsWith(InName, ESearchCase::IgnoreCase) && View[View.Len() - InName.Len() - 1] == TEXT('-');
	};
	// Keyed by the name and whether the exact name counts
	static TMap<FString, TWeakObjectPtr<UClass>> FoundByName;
	FString Key(bInExactNameToo ? TEXT("=") : TEXT("-"));
	Key.Append(InName);
	TWeakObjectPtr<UClass>& Found = FoundByName.FindOrAdd(MoveTemp(Key));
	if (UClass* Class = Found.Get(); Class != nullptr && IsLiveAndNamed(*Class))
	{
		return Class;
	}
	Found.Reset();
	for (TObjectIterator<UClass> It; It; ++It)
	{
		if (IsLiveAndNamed(**It))
		{
			Found = *It;
			return *It;
		}
	}
	return nullptr;
}

/**
 * Deletes the asset package InPackageName, an asset a test made in a plugin with Verse asset reflection (outside its content folder, so that
 * Verse generates a class for it), with its folder, then builds Verse (BuildVerseAsNewSession) so that the asset's generated class is
 * dropped. The package is unloaded first, after a new blank map. Nothing is done when the package's file is not on disk. False, with an error
 * added to InTest, when the package does not unload, its folder cannot be deleted or Verse does not build. A Verse build of another editor of
 * the project at the same time may fail on the deleted asset: the tests that make such assets run one editor at a time.
 */
inline bool DeleteVerseReflectedTestAsset(FAutomationTestBase& InTest, const TCHAR* InPackageName)
{
	const FString Filename = FPackageName::LongPackageNameToFilename(InPackageName, FPackageName::GetAssetPackageExtension());
	if (!IFileManager::Get().FileExists(*Filename))
	{
		return true;
	}
	if (UPackage* Package = FindPackage(nullptr, InPackageName))
	{
		UEditorLoadingAndSavingUtils::NewBlankMap(/*bSaveExistingMap*/ false);
		Package->SetDirtyFlag(false);
		ForEachObjectWithPackage(Package, [](UObject* Object)
		{
			if (Object->IsAsset())
			{
				FAssetRegistryModule::AssetDeleted(Object);
			}
			return true;
		}, EGetObjectsFlags::None);
		FText UnloadError;
		if (!UPackageTools::UnloadPackages({ Package }, UnloadError, /*bUnloadDirtyPackages*/ true))
		{
			InTest.AddError(FString::Printf(TEXT("The test asset '%s' did not unload: %s"), InPackageName, *UnloadError.ToString()));
			return false;
		}
		// UnloadPackages also succeeds for a package a reference keeps in memory
		if (FindPackage(nullptr, InPackageName) != nullptr)
		{
			InTest.AddError(FString::Printf(TEXT("The test asset '%s' is still in memory after it was unloaded"), InPackageName));
			return false;
		}
	}
	if (!IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Filename), /*RequireExists*/ false, /*Tree*/ true))
	{
		InTest.AddError(FString::Printf(TEXT("The folder of the test asset '%s' could not be deleted"), InPackageName));
		return false;
	}
	return BuildVerseAsNewSession(InTest, Filename);
}

/**
 * InName, an object name built from Verse field names, with the mangling of each of those names removed: the name is split where each
 * mangled part starts ("__verse_0x", then the name's hash and an underscore) and every part goes through Verse::Names::UEPropToVerseName,
 * which removes the mangling only at the start of its argument. Example: the object name
 * "__verse_0x1A2B3C4D_Details_1___verse_0x5E6F7A8B_Details" holds two mangled field names (hashes 1A2B3C4D and 5E6F7A8B, both of the
 * field Details); its Verse name is "Details_1_Details". A name with no mangled part is returned as it is.
 */
inline FString UEObjectNameToVerseName(FStringView InName)
{
	const FStringView MangledPrefix = TEXT("__verse_0x");
	int32 PartStart = UE::String::FindFirst(InName, MangledPrefix);
	if (PartStart == INDEX_NONE)
	{
		return FString(InName);
	}
	FString Out(InName.Left(PartStart));
	while (PartStart != INDEX_NONE)
	{
		const int32 Next = UE::String::FindFirst(InName.RightChop(PartStart + MangledPrefix.Len()), MangledPrefix);
		const int32 PartEnd = Next == INDEX_NONE ? InName.Len() : PartStart + MangledPrefix.Len() + Next;
		Out += ::Verse::Names::UEPropToVerseName(InName.Mid(PartStart, PartEnd - PartStart));
		PartStart = Next == INDEX_NONE ? INDEX_NONE : PartEnd;
	}
	return Out;
}

/** The operations of a level, one "Name=Operation" each, sorted: for comparing two operation maps as text. */
inline FString DescribeLevelOperations(const TMap<FName, EOverriddenPropertyOperation>& InOperations)
{
	TArray<FString> Lines;
	for (const TPair<FName, EOverriddenPropertyOperation>& Pair : InOperations)
	{
		Lines.Add(FString::Printf(TEXT("%s=%d"), *Pair.Key.ToString(), int32(Pair.Value)));
	}
	Lines.Sort();
	return FString::Join(Lines, TEXT(", "));
}

/**
 * The packages of the levels loaded in the world of InWorldMetaData whose entities its store does not hold: every loaded level other than
 * the persistent one.
 *
 * Examples, each listed: a loaded level instance placed in the world, a loaded streaming level of the world, and a loaded level saved in
 * the folder of the world package (the folder does not make the level's package one the scan reads).
 *
 * They are listed because the scan does not read those levels (the scan reads the world package and the external entity packages of the world
 * package's entities, ScanWorldPackageMetaData). The levels' entities have no metadata here, not even a flagged record: no reader can answer
 * for them.
 *
 * The packages are chosen and named as follows:
 *   - loaded levels only: a level not loaded is not a level of the world yet;
 *   - named by GetPackageIdentityName: a level instance's package is instanced in memory under another name, and the package's identity
 *     name is the one the package's file and every other metadata key use.
 */
inline void GetUnscannedLevelPackages(const UEntityWorldMetaData& InWorldMetaData, TArray<FName>& OutPackages)
{
	OutPackages.Reset();
	const UWorld* World = InWorldMetaData.GetWorld();
	if (World == nullptr)
	{
		return;
	}
	// The scan reads the persistent level's package and its external entity packages only: any other loaded level is not read, wherever
	// its package is (a level saved in the folder of the world package included)
	for (const ULevel* Level : World->GetLevels())
	{
		const UPackage* Package = Level != nullptr && Level != World->PersistentLevel ? Level->GetPackage() : nullptr;
		if (Package != nullptr)
		{
			FName PackageName = UE::EntityMetaData::GetPackageIdentityName(*Package);
			OutPackages.AddUnique(PackageName);
		}
	}
}

} // namespace UE::EntityMetaData::Tests::Utils

/**
 * Statement of the RunTest of a test that reads prefab or world metadata without saving content or opening a map for it: entity metadata is
 * enabled for the test's duration (UE::EntityMetaData::Tests::Utils::FScopedMetaDataEnabled). The test fails at once when it cannot be set.
 */
#define UE_ENTITY_METADATA_ENABLED_TEST_SETTINGS() const UE::EntityMetaData::Tests::Utils::FScopedMetaDataEnabled EntityMetaDataEnabled; if (!EntityMetaDataEnabled.CheckApplied(*this)) { return false; }

/**
 * Statement of the RunTest of every test that reads the store of an editor world (UEntityWorldMetaData), ahead of anything that opens a map:
 * entity metadata is enabled for the test's duration (UE::EntityMetaData::Tests::Utils::FScopedMetaDataEnabled), so editor worlds read
 * their entity metadata. The test fails at once when it cannot be set (from the console).
 */
#define UE_ENTITY_METADATA_WORLD_READING_TEST_SETTINGS() const UE::EntityMetaData::Tests::Utils::FScopedMetaDataEnabled EntityMetaDataWorldReading; if (!EntityMetaDataWorldReading.CheckApplied(*this)) { return false; }

/**
 * First statement of the RunTest of every test that saves entity metadata content: the settings it needs for its duration
 * (UE::EntityMetaData::Tests::Utils::FScopedSavingTestSettings); the test fails at once when one of them is not in effect (a variable that
 * does not exist, or one set from the console), rather than going on with other settings. In a target without the package offset table
 * (WITH_OFFSET_TABLE, which CoreUObject defines to 1 unless the target sets it to 0) no record is saved, so there is nothing to check: the
 * test says it is skipped and succeeds, and TestUtils.OffsetTableCompiledIn is the one test that fails.
 * UE_ENTITY_METADATA_SAVING_TEST_SETTINGS_WITH(bOneFilePerEntity, bVerseMaterialsWithoutRendering) is the same with those two settings
 * chosen by the test (FScopedSavingTestSettings).
 */
#if WITH_OFFSET_TABLE
#define UE_ENTITY_METADATA_SAVING_TEST_SETTINGS_WITH(bOneFilePerEntity, bVerseMaterialsWithoutRendering) const UE::EntityMetaData::Tests::Utils::FScopedSavingTestSettings EntityMetaDataSavingTestSettings(bOneFilePerEntity, bVerseMaterialsWithoutRendering); if (!EntityMetaDataSavingTestSettings.AreApplied(*this)) { return false; }
#else
#define UE_ENTITY_METADATA_SAVING_TEST_SETTINGS_WITH(bOneFilePerEntity, bVerseMaterialsWithoutRendering) { AddInfo(TEXT("The package offset table that locates the structured metadata is not compiled into this target (WITH_OFFSET_TABLE is 0): skipped (TestUtils.OffsetTableCompiledIn fails)")); return true; }
#endif
#define UE_ENTITY_METADATA_SAVING_TEST_SETTINGS() UE_ENTITY_METADATA_SAVING_TEST_SETTINGS_WITH(true, true)

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
