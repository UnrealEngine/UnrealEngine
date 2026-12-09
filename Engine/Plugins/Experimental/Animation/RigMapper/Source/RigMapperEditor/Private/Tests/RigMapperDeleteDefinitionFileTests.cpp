// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "RigMapperAssetService.h"
#include "RigMapperDefinition.h"
#include "RigMapperEditorGraphUtils.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraph.h"
#include "RigMapperGraphScriptTypes.h"
#include "RigMapperGraphService.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

/**
 * UE-417801: DeleteDefinition reported success for a definition loaded from disk while its package file stayed on disk,
 * so the definition came back after an editor restart. These tests delete saved definitions and check the disk.
 * Helpers are copied from RigMapperAssetLifecycleTests.cpp.
 */
namespace UE::RigMapper::EditorGraph::Tests::DeleteDefinitionFile
{
	static const FString TestRoot = TEXT("/Temp/RigMapperDeleteDefinitionFile");

	/** Routes the services' transactions into a private buffer. Restore before unloading: the buffer references the assets. */
	class FScopedPrivateUndo
	{
	public:
		UE_NONCOPYABLE(FScopedPrivateUndo);

		FScopedPrivateUndo()
		{
			if (GEditor)
			{
				Displaced.Reset(GEditor->Trans);
				UTransBuffer* Buffer = NewObject<UTransBuffer>();
				Buffer->Initialize(4 * 1024 * 1024);
				Private.Reset(Buffer);
				GEditor->Trans = Buffer;
			}
		}

		~FScopedPrivateUndo()
		{
			Restore();
		}

		void Restore()
		{
			if (!Private.IsValid())
			{
				return;
			}
			if (GEditor && GEditor->Trans == Private.Get())
			{
				GEditor->Trans = Displaced.Get();
			}
			Private->Reset(NSLOCTEXT("RigMapperDeleteDefinitionFile", "DiscardScopedPrivateUndo", "Discard test undo history"));
			Private.Reset();
			Displaced.Reset();
		}

	private:
		TStrongObjectPtr<UTransactor> Displaced;
		TStrongObjectPtr<UTransBuffer> Private;
	};

	static FString MakeAssetPath(const FString& InPrefix)
	{
		return TestRoot + TEXT("/") + InPrefix + TEXT("_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	}

	static FString GetPackageFilename(const FString& InPackageName)
	{
		return FPackageName::LongPackageNameToFilename(InPackageName, FPackageName::GetAssetPackageExtension());
	}

	static void DeleteSavedFile(const FString& InPackageName)
	{
		const FString Filename = GetPackageFilename(InPackageName);
		FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Filename, false);
		IFileManager::Get().Delete(*Filename, false, true, true);
	}

	/** Lets the next garbage collection reclaim a test package: its assets are standalone, which the editor's keep flags preserve. */
	static void ReleaseTestPackage(const FString& InPackageName)
	{
		if (UPackage* Package = FindPackage(nullptr, *InPackageName))
		{
			TArray<UObject*> Objects;
			GetObjectsWithPackage(Package, Objects, EGetObjectsFlags::None);
			IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
			for (UObject* Object : Objects)
			{
				if (AssetRegistry && Object->IsAsset() && AssetRegistry->GetAssetByObjectPath(FSoftObjectPath(Object)).IsValid())
				{
					AssetRegistry->AssetDeleted(Object);
				}
				Object->ClearFlags(RF_Standalone);
			}
			Package->ClearFlags(RF_Standalone);
			Package->MarkAsGarbage();
		}
	}

	static FRigMapperScriptNodeSpec Spec(ERigMapperFeatureType InType, const FString& InName)
	{
		FRigMapperScriptNodeSpec Result;
		Result.NodeType = InType;
		Result.Name = InName;
		return Result;
	}

	static FRigMapperScriptLinkSpec Link(const FString& InFrom, const FString& InTo, int32 InIndex = 0)
	{
		FRigMapperScriptLinkSpec Result;
		Result.FromName = InFrom;
		Result.ToName = InTo;
		Result.InputIndex = InIndex;
		return Result;
	}

	/** Creates a definition with a couple of nodes through the services and saves it. Returns its object path, or empty. */
	static FString CreateAndSave(const FString& InAssetPath, FAutomationTestBase& InTest)
	{
		FScopedPrivateUndo PrivateUndo;
		FRigMapperScriptAssetInfo Created = URigMapperAssetService::CreateDefinition(InAssetPath, false);
		if (!InTest.TestTrue(*FString::Printf(TEXT("CreateDefinition succeeds: %s"), *Created.Status), Created.bSucceeded)
			|| !InTest.TestNotNull(TEXT("Created definition"), Created.Definition.Get()))
		{
			return FString();
		}
		URigMapperDefinition* Definition = Created.Definition;
		const bool bBuilt = InTest.TestTrue(TEXT("Add input"),
				URigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Input, TEXT("A"))).bSucceeded)
			&& InTest.TestTrue(TEXT("Add weighted sum"),
				URigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::WeightedSum, TEXT("Blend"))).bSucceeded)
			&& InTest.TestTrue(TEXT("Add output"),
				URigMapperGraphService::AddNode(Definition, Spec(ERigMapperFeatureType::Output, TEXT("Y"))).bSucceeded)
			&& InTest.TestTrue(TEXT("Connect A to Blend"), URigMapperGraphService::Connect(Definition, Link(TEXT("A"), TEXT("Blend"))).bSucceeded)
			&& InTest.TestTrue(TEXT("Connect Blend to Y"), URigMapperGraphService::Connect(Definition, Link(TEXT("Blend"), TEXT("Y"))).bSucceeded);
		if (!bBuilt)
		{
			return FString();
		}
		const FRigMapperScriptAssetInfo Saved = URigMapperAssetService::SaveDefinition(Definition);
		if (!InTest.TestTrue(*FString::Printf(TEXT("SaveDefinition succeeds: %s"), *Saved.Status), Saved.bSucceeded))
		{
			return FString();
		}
		InTest.TestTrue(TEXT("The saved package file exists"), IFileManager::Get().FileExists(*GetPackageFilename(InAssetPath)));
		return Created.AssetPath;
	}

	/** Unloads the saved package completely, as an editor restart would, and confirms nothing of it is left in memory. */
	static bool Unload(const FString& InPackageName, const FString& InObjectPath, FAutomationTestBase& InTest)
	{
		if (UPackage* Package = FindPackage(nullptr, *InPackageName))
		{
			// The registry entry is kept: a real restart lists the saved asset again.
			TArray<UObject*> Objects;
			GetObjectsWithPackage(Package, Objects, EGetObjectsFlags::None);
			for (UObject* Object : Objects)
			{
				Object->ClearFlags(RF_Standalone);
			}
			Package->ClearFlags(RF_Standalone);
			ResetLoaders(Package);
			Package->MarkAsGarbage();
		}
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		return InTest.TestNull(TEXT("GC unloaded the definition"), FindObject<URigMapperDefinition>(nullptr, *InObjectPath))
			&& InTest.TestNull(TEXT("GC unloaded the package"), FindPackage(nullptr, *InPackageName));
	}

	/** Loads the definition from disk as script load_asset does, and initializes its editor graph as the service verbs do. */
	static URigMapperDefinition* Reload(const FString& InObjectPath, FAutomationTestBase& InTest)
	{
		URigMapperDefinition* Loaded = LoadObject<URigMapperDefinition>(nullptr, *InObjectPath);
		if (!InTest.TestNotNull(TEXT("The definition reloads from disk"), Loaded))
		{
			return nullptr;
		}
		InTest.TestTrue(TEXT("The reloaded definition has input A"), Loaded->Inputs.Contains(TEXT("A")));
		InTest.TestNotNull(TEXT("The reloaded definition's editor graph initializes"),
			UE::RigMapper::EditorGraph::FindInitializedGraph(Loaded));
		return Loaded;
	}

	/** The service warns when the engine left the file and it removes it itself: allowed, not required, as that is engine behavior. */
	static void AllowLeftFileWarning(FAutomationTestBase& InTest)
	{
		InTest.AddExpectedMessage(TEXT("left its package file"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
	}

	/** The checks UE-417801 needs after a successful delete: nothing on disk, in the registry or in memory. */
	static void TestDeletedEverywhere(const FString& InPackageName, const FString& InObjectPath, FAutomationTestBase& InTest)
	{
		InTest.TestFalse(TEXT("The package file is gone"), IFileManager::Get().FileExists(*GetPackageFilename(InPackageName)));
		InTest.TestFalse(TEXT("The package no longer exists on disk"), FPackageName::DoesPackageExist(InPackageName));
		if (IAssetRegistry* AssetRegistry = IAssetRegistry::Get())
		{
			InTest.TestFalse(TEXT("The asset registry no longer lists the definition"),
				AssetRegistry->GetAssetByObjectPath(FSoftObjectPath(InObjectPath), /*bIncludeOnlyOnDiskAssets=*/true).IsValid());
		}
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		InTest.TestNull(TEXT("The definition is no longer findable"), FindObject<URigMapperDefinition>(nullptr, *InObjectPath));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperDeleteLoadedDefinitionFileTest,
	"RigMapper.AssetLifecycle.DeleteLoadedDefinitionFile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperDeleteLoadedDefinitionFileTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::DeleteDefinitionFile;

	const FString AssetPath = MakeAssetPath(TEXT("RM_DeleteLoaded"));
	ON_SCOPE_EXIT
	{
		ReleaseTestPackage(AssetPath);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		DeleteSavedFile(AssetPath);
	};

	const FString ObjectPath = CreateAndSave(AssetPath, *this);
	if (ObjectPath.IsEmpty() || !Unload(AssetPath, ObjectPath, *this))
	{
		return false;
	}
	URigMapperDefinition* Loaded = Reload(ObjectPath, *this);
	if (!Loaded)
	{
		return false;
	}

	AllowLeftFileWarning(*this);
	const FRigMapperScriptAssetInfo Deleted = URigMapperAssetService::DeleteDefinition(Loaded, true, true);
	Loaded = nullptr;
	TestTrue(*FString::Printf(TEXT("DeleteDefinition of a loaded definition succeeds: %s"), *Deleted.Status), Deleted.bSucceeded);
	TestDeletedEverywhere(AssetPath, ObjectPath, *this);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperDeleteSameSessionDefinitionFileTest,
	"RigMapper.AssetLifecycle.DeleteSameSessionDefinitionFile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperDeleteSameSessionDefinitionFileTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::DeleteDefinitionFile;

	const FString AssetPath = MakeAssetPath(TEXT("RM_DeleteSameSession"));
	ON_SCOPE_EXIT
	{
		ReleaseTestPackage(AssetPath);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		DeleteSavedFile(AssetPath);
	};

	// Saved, then deleted without an unload in between.
	const FString ObjectPath = CreateAndSave(AssetPath, *this);
	if (ObjectPath.IsEmpty())
	{
		return false;
	}
	URigMapperDefinition* Definition = FindObject<URigMapperDefinition>(nullptr, *ObjectPath);
	if (!TestNotNull(TEXT("The saved definition is in memory"), Definition))
	{
		return false;
	}
	AllowLeftFileWarning(*this);
	const FRigMapperScriptAssetInfo Deleted = URigMapperAssetService::DeleteDefinition(Definition, true, true);
	Definition = nullptr;
	TestTrue(*FString::Printf(TEXT("DeleteDefinition in the same session succeeds: %s"), *Deleted.Status), Deleted.bSucceeded);
	TestDeletedEverywhere(AssetPath, ObjectPath, *this);

	// Never saved: no file exists, and that is still a success.
	const FString UnsavedPath = MakeAssetPath(TEXT("RM_DeleteUnsaved"));
	ON_SCOPE_EXIT
	{
		ReleaseTestPackage(UnsavedPath);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	};
	FScopedPrivateUndo PrivateUndo;
	const FRigMapperScriptAssetInfo Unsaved = URigMapperAssetService::CreateDefinition(UnsavedPath, false);
	if (!TestTrue(*FString::Printf(TEXT("CreateDefinition succeeds: %s"), *Unsaved.Status), Unsaved.bSucceeded))
	{
		return false;
	}
	const FRigMapperScriptAssetInfo UnsavedDeleted = URigMapperAssetService::DeleteDefinition(Unsaved.Definition, true, true);
	TestTrue(*FString::Printf(TEXT("DeleteDefinition of a never-saved definition succeeds: %s"), *UnsavedDeleted.Status),
		UnsavedDeleted.bSucceeded);
	TestFalse(TEXT("A never-saved definition has no package file"), IFileManager::Get().FileExists(*GetPackageFilename(UnsavedPath)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRigMapperDeleteDefinitionResultMatchesDiskTest,
	"RigMapper.AssetLifecycle.DeleteDefinitionResultMatchesDisk",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRigMapperDeleteDefinitionResultMatchesDiskTest::RunTest(const FString& Parameters)
{
	using namespace UE::RigMapper::EditorGraph::Tests::DeleteDefinitionFile;

	const FString AssetPath = MakeAssetPath(TEXT("RM_DeleteReadOnly"));
	const FString Filename = GetPackageFilename(AssetPath);
	IPlatformFile& Platform = FPlatformFileManager::Get().GetPlatformFile();
	ON_SCOPE_EXIT
	{
		ReleaseTestPackage(AssetPath);
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		DeleteSavedFile(AssetPath);
	};

	const FString ObjectPath = CreateAndSave(AssetPath, *this);
	if (ObjectPath.IsEmpty() || !Unload(AssetPath, ObjectPath, *this))
	{
		return false;
	}
	// A read-only file stands in for one that cannot be removed. Whether the engine's cleanup removes a read-only file is
	// not asserted; the service's result must match what is left on disk either way.
	if (!TestTrue(TEXT("Make the test package file read-only"), Platform.SetReadOnly(*Filename, true)))
	{
		return false;
	}
	URigMapperDefinition* Loaded = Reload(ObjectPath, *this);
	if (!Loaded)
	{
		return false;
	}
	AllowLeftFileWarning(*this);
	const FRigMapperScriptAssetInfo Deleted = URigMapperAssetService::DeleteDefinition(Loaded, true, true);
	Loaded = nullptr;
	if (IFileManager::Get().FileExists(*Filename))
	{
		TestFalse(TEXT("A delete that leaves the package file reports failure"), Deleted.bSucceeded);
		TestTrue(*FString::Printf(TEXT("The failure names the file left on disk: %s"), *Deleted.Status), Deleted.Status.Contains(Filename));
	}
	else
	{
		TestTrue(*FString::Printf(TEXT("A delete that removed the package file succeeds: %s"), *Deleted.Status), Deleted.bSucceeded);
	}
	return true;
}

#endif
