// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Reverse.h"
#include "AssetCompilingManager.h"
#include "Editor.h"
#include "Engine/EngineTypes.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EntityClassMetaData.h"
#include "EntityMetaDataCompare.h"
#include "EntityMetaDataDump.h"
#include "EntityMetaDataEnabledForTests.h"
#include "EntityMetaDataPackageScan.h"
#include "EntityMetaDataStore.h"
#include "EntityMetaDataStoreTestTypes.h"
#include "EntityMetaDataTestHooksPrivate.h"
#include "EntityMetaDataTestUtils.h"
#include "EntityWorldMetaData.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Read/EntityMetaDataResolve.h"
#include "Compose/EntityMetaDataCompose.h"
#include "Subsystems/SubsystemCollection.h"
#include "Tests/EntityMetaDataTestTypes.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

/**
 * Tests that the EntityMetaData subsystems are created for the right owners (UEntityClassMetaData on the editor,
 * UEntityWorldMetaData on editor worlds only), that the store stays consistent as packages are applied and removed,
 * and that stores compare field by field.
 */
namespace EntityMetaDataTests
{
	using namespace UE::EntityMetaData;

	static const TCHAR* WorldPackage = TEXT("/Temp/EntityMetaDataTest");
	static const TCHAR* ExternalPackage = TEXT("/Temp/EntityMetaDataTest/X");
	static const TCHAR* LevelPath = TEXT("/Temp/EntityMetaDataTest.EntityMetaDataTest:PersistentLevel.LevelEntity");
	static const TCHAR* APath = TEXT("/Temp/EntityMetaDataTest.EntityMetaDataTest:PersistentLevel.LevelEntity.A");
	static const TCHAR* BPath = TEXT("/Temp/EntityMetaDataTest.EntityMetaDataTest:PersistentLevel.LevelEntity.A.B");
	static const TCHAR* XPath = TEXT("/Temp/EntityMetaDataTest.EntityMetaDataTest:PersistentLevel.LevelEntity.A.X");
	static const TCHAR* NPath = TEXT("/Temp/EntityMetaDataTest.EntityMetaDataTest:PersistentLevel.LevelEntity.N");
	static const TCHAR* NXPath = TEXT("/Temp/EntityMetaDataTest.EntityMetaDataTest:PersistentLevel.LevelEntity.N.X");

	static FPackageEntity& AddEntity(FPackageContents& Contents, const TCHAR* Path, bool bExternalPackage = false)
	{
		FPackageEntity& Entity = Contents.Entities.AddDefaulted_GetRef();
		Entity.Path = FSoftObjectPath(Path);
		Entity.bExternalPackage = bExternalPackage;
		return Entity;
	}

	template <typename T>
	static void AddMetadata(FPackageEntity& Entity, const T& Value)
	{
		Entity.Metadata.AddDefaulted_GetRef().Value = FInstancedStruct::Make(Value);
	}

	static FPackageContents MakeContents(const TCHAR* PackageName)
	{
		FPackageContents Contents;
		Contents.PackageName = FName(PackageName);
		return Contents;
	}

	static FTransform MakeTranslation(double X)
	{
		return FTransform(FVector(X, 0.0, 0.0));
	}

	static FEntityMetaDataStoreTestValue MakeTransformMetadata(const FTransform& InLocalTransform, UObject* InOrigin = nullptr)
	{
		FEntityMetaDataStoreTestValue MetadataStruct;
		MetadataStruct.LocalTransform = InLocalTransform;
		MetadataStruct.Origin = InOrigin;
		return MetadataStruct;
	}

	static TArray<FEntityMetaDataId> GetReferencers(const FEntityMetaDataStore& Store, const UObject* Object)
	{
		TArray<FEntityMetaDataId> Ids;
		Store.GetReferencers(Object, Ids);
		return Ids;
	}

	/** Objects of the test class in the transient package, kept alive by the array. */
	static TArray<TStrongObjectPtr<UObject>> MakeTestObjects(int32 Num)
	{
		TArray<TStrongObjectPtr<UObject>> Objects;
		for (int32 Index = 0; Index < Num; ++Index)
		{
			Objects.Emplace(NewObject<UEntityMetaDataTestObject>(GetTransientPackage()));
		}
		return Objects;
	}

	static double GetTranslation(const FEntityMetaDataStore& Store, FEntityMetaDataId Id)
	{
		const FEntityMetaDataStoreTestValue* Transform = Store.FindMetadata<FEntityMetaDataStoreTestValue>(Id);
		return Transform ? Transform->LocalTransform.GetTranslation().X : -1.0;
	}

	BEGIN_DEFINE_SPEC(FEntityMetaDataTestFixture, "SceneGraph.EntityMetaData", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		/** Checks the tree links, the path lookup, package ownership and metadata refs of every record. */
		void TestStoreInvariants(const FEntityMetaDataStore& Store);

		/**
		 * Turns SceneGraph.EntityMetaData.Enabled on and creates the subsystems on the editor and the loaded worlds, unless they
		 * already exist. DisableSubsystems undoes what EnableSubsystems did.
		 */
		void EnableSubsystems();
		void DisableSubsystems();
		bool bSubsystemsEnabledByTest = false;
	END_DEFINE_SPEC(FEntityMetaDataTestFixture)

	void FEntityMetaDataTestFixture::EnableSubsystems()
	{
		if (IsEnabled())
		{
			return;
		}

		IConsoleVariable* EnabledCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.EntityMetaData.Enabled"));
		if (!TestNotNull(TEXT("SceneGraph.EntityMetaData.Enabled is registered"), EnabledCVar))
		{
			return;
		}

		// Creates the subsystems (UE::EntityMetaData::OnEnabledChanged)
		EnabledCVar->Set(true, ECVF_SetByCode);
		bSubsystemsEnabledByTest = true;
	}

	void FEntityMetaDataTestFixture::DisableSubsystems()
	{
		if (!bSubsystemsEnabledByTest)
		{
			return;
		}

		bSubsystemsEnabledByTest = false;
		// Removes the subsystems (UE::EntityMetaData::OnEnabledChanged)
		if (IConsoleVariable* EnabledCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.EntityMetaData.Enabled")))
		{
			EnabledCVar->Unset(ECVF_SetByCode);
		}
	}

	void FEntityMetaDataTestFixture::TestStoreInvariants(const FEntityMetaDataStore& Store)
	{
		int32 NumVisited = 0;
		int32 NumRoots = 0;
		Store.ForEachEntityDepthFirst([this, &Store, &NumVisited, &NumRoots](FEntityMetaDataId Id, int32 Depth)
		{
			++NumVisited;
			const FEntityRecord& Record = Store.GetRecord(Id);
			const FEntityMetaDataId Parent = Store.GetParent(Id);
			if (!Parent.IsSet())
			{
				++NumRoots;
				TestEqual(TEXT("Root is at depth 0"), Depth, 0);
			}
			else
			{
				TestTrue(TEXT("Parent is valid"), Store.IsValid(Parent));
				TestTrue(TEXT("Child path extends its parent's path"),
					Record.Path.ToString().StartsWith(Store.GetEntityPath(Parent).ToString()));
				bool bListedByParent = false;
				Store.ForEachChild(Parent, [Id, &bListedByParent](FEntityMetaDataId Child)
				{
					bListedByParent |= Child == Id;
				});
				TestTrue(TEXT("Parent lists the child"), bListedByParent);
				if (!Record.bExternalPackage)
				{
					TestEqual(TEXT("In-package child shares the parent's package"), Store.GetPackageName(Id), Store.GetPackageName(Parent));
				}
			}

			TestEqual(TEXT("Path round trips through FindEntity"), Store.FindEntity(Record.Path), Id);
			TestTrue(TEXT("Owned by a package"), Store.HasPackage(Store.GetPackageName(Id)));
			for (const FMetadataRef& Ref : Store.GetMetadataRefs(Id))
			{
				const TConstArrayView<FMetadataPool> Pools = Store.GetMetadataPools();
				if (TestTrue(TEXT("Metadata ref points inside a pool"), Pools.IsValidIndex(Ref.Pool) && static_cast<int32>(Ref.Index) < Pools[Ref.Pool].Count))
				{
					TestEqual(TEXT("Pool element knows its owner"), Pools[Ref.Pool].Owners[Ref.Index], Id.Index);
				}
			}
		});

		TestEqual(TEXT("Depth-first visit reaches every entity"), NumVisited, Store.Num());
		TestEqual(TEXT("Root count"), NumRoots, Store.NumRoots());
	}

	void FEntityMetaDataTestFixture::Define()
	{
		Describe("UEntityClassMetaData", [this]()
		{
			BeforeEach([this]()
			{
				EnableSubsystems();
			});

			AfterEach([this]()
			{
				DisableSubsystems();
			});

			It("IsAvailableFromEditor", [this]()
			{
				TestNotNull(TEXT("GEditor"), GEditor);
				TestNotNull(TEXT("UEntityClassMetaData::Get()"), UEntityClassMetaData::Get());
			});

			// Prefab_RepTest_ParentChild derives from Prefab_RepTest_Entity_Simple and adds ChildOne, ChildTwo and a grandchild SubChildThree
			It("ReadsAPrefabTemplateTreeWithoutLoadingIt", [this]()
			{
				UEntityClassMetaData* MetaData = UEntityClassMetaData::Get();
				if (!TestNotNull(TEXT("UEntityClassMetaData::Get()"), MetaData))
				{
					return;
				}

				const FTopLevelAssetPath ClassPath(TEXT("/EntityFramework/ReplicationTest/Prefab_RepTest_ParentChild.Prefab_RepTest_ParentChild_C"));
				const UE::EntityMetaData::FEntityClassMetaData* ClassMetaData = MetaData->FindOrLoad(ClassPath);
				if (!TestNotNull(TEXT("Prefab class metadata"), ClassMetaData))
				{
					return;
				}

				TestEqual(TEXT("Class path"), ClassMetaData->ClassPath, ClassPath);
				TestEqual(TEXT("Package"), ClassMetaData->PackageName, FName(TEXT("/EntityFramework/ReplicationTest/Prefab_RepTest_ParentChild")));
				TestEqual(TEXT("Parent class"), ClassMetaData->ParentClassPath,
					FTopLevelAssetPath(TEXT("/EntityFramework/ReplicationTest/Prefab_RepTest_Entity_Simple.Prefab_RepTest_Entity_Simple_C")));

				const UE::EntityMetaData::FEntityMetaDataStore& Templates = ClassMetaData->Templates;
				if (!TestEqual(TEXT("One root: the class default object"), Templates.NumRoots(), 1))
				{
					return;
				}
				FEntityMetaDataId Root;
				Templates.ForEachRoot([&Root](FEntityMetaDataId Id)
				{
					Root = Id;
				});
				TestEqual(TEXT("Root is the CDO"), Templates.GetRecord(Root).Name, FName(TEXT("Default__Prefab_RepTest_ParentChild_C")));

				TSet<FName> ChildNames;
				Templates.ForEachChild(Root, [&Templates, &ChildNames](FEntityMetaDataId Child)
				{
					ChildNames.Add(Templates.GetRecord(Child).Name);
				});
				TestTrue(TEXT("ChildOne is a template child"), ChildNames.Contains(FName(TEXT("ChildOne"))));
				TestTrue(TEXT("ChildTwo is a template child"), ChildNames.Contains(FName(TEXT("ChildTwo"))));
				TestFalse(TEXT("Components are not entities"), ChildNames.Contains(FName(TEXT("transform_component"))));

				int32 SubChildDepth = INDEX_NONE;
				Templates.ForEachEntityDepthFirst([&Templates, &SubChildDepth](FEntityMetaDataId Id, int32 Depth)
				{
					if (Templates.GetRecord(Id).Name == FName(TEXT("SubChildThree")))
					{
						SubChildDepth = Depth;
					}
				});
				TestEqual(TEXT("SubChildThree is a grandchild of the CDO"), SubChildDepth, 2);

				TestTrue(TEXT("Second request is served from the cache"), MetaData->Find(ClassPath) == ClassMetaData);
				TestNotNull(TEXT("The parent prefab was read as well"), MetaData->Find(ClassMetaData->ParentClassPath));

				MetaData->InvalidatePackage(ClassMetaData->PackageName);
				TestNull(TEXT("Invalidated package drops the class"), MetaData->Find(ClassPath));
				TestNotNull(TEXT("Class is read again on request"), MetaData->FindOrLoad(ClassPath));
			});

			// Prefab_RepTest_ParentChild derives from Prefab_RepTest_Entity_Simple: dropping the parent drops the derived class too
			It("InvalidatesDerivedClassesWithTheirParent", [this]()
			{
				UEntityClassMetaData* MetaData = UEntityClassMetaData::Get();
				if (!TestNotNull(TEXT("UEntityClassMetaData::Get()"), MetaData))
				{
					return;
				}

				const FTopLevelAssetPath DerivedPath(TEXT("/EntityFramework/ReplicationTest/Prefab_RepTest_ParentChild.Prefab_RepTest_ParentChild_C"));
				const FTopLevelAssetPath ParentPath(TEXT("/EntityFramework/ReplicationTest/Prefab_RepTest_Entity_Simple.Prefab_RepTest_Entity_Simple_C"));
				if (!TestNotNull(TEXT("Derived prefab class metadata"), MetaData->FindOrLoad(DerivedPath))
					|| !TestNotNull(TEXT("The parent was read with it"), MetaData->Find(ParentPath)))
				{
					return;
				}

				TArray<FTopLevelAssetPath> Invalidated;
				const FDelegateHandle Handle = MetaData->OnClassesInvalidated().AddLambda([&Invalidated](TConstArrayView<FTopLevelAssetPath> ClassPaths)
				{
					Invalidated.Append(ClassPaths.GetData(), ClassPaths.Num());
				});
				MetaData->InvalidatePackage(ParentPath.GetPackageName());
				MetaData->OnClassesInvalidated().Remove(Handle);

				TestNull(TEXT("The parent is dropped"), MetaData->Find(ParentPath));
				TestNull(TEXT("The derived class is dropped with it"), MetaData->Find(DerivedPath));
				TestTrue(TEXT("Both are reported"), Invalidated.Contains(ParentPath) && Invalidated.Contains(DerivedPath));
				TestNotNull(TEXT("The derived class is read again on request"), MetaData->FindOrLoad(DerivedPath));
			});

			It("ReturnsNullForNonPrefabClasses", [this]()
			{
				UEntityClassMetaData* MetaData = UEntityClassMetaData::Get();
				if (!TestNotNull(TEXT("UEntityClassMetaData::Get()"), MetaData))
				{
					return;
				}
				TestNull(TEXT("Native class"), MetaData->FindOrLoad(FTopLevelAssetPath(TEXT("/Script/Entity.BaseEntity"))));
				TestNull(TEXT("Verse class without a package file"),
					MetaData->FindOrLoad(FTopLevelAssetPath(TEXT("/EntityFramework/_Verse/VNI/Entity.entity"))));
				TestNull(TEXT("Empty path"), MetaData->FindOrLoad(FTopLevelAssetPath()));
			});
		});

		Describe("UEntityWorldMetaData", [this]()
		{
			BeforeEach([this]()
			{
				EnableSubsystems();
			});

			AfterEach([this]()
			{
				DisableSubsystems();
			});

			It("ExistsOnEditorWorld", [this]()
			{
				UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
				TestNotNull(TEXT("Editor world"), EditorWorld);
				TestNotNull(TEXT("UEntityWorldMetaData::Get(EditorWorld)"), UEntityWorldMetaData::Get(EditorWorld));
			});

			It("DoesNotExistOnGameWorld", [this]()
			{
				UWorld* GameWorld = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false);
				if (!TestNotNull(TEXT("Game world"), GameWorld))
				{
					return;
				}
				ON_SCOPE_EXIT
				{
					GameWorld->DestroyWorld(/*bInformEngineOfWorld*/ false);
					GameWorld->RemoveFromRoot();
					GameWorld->MarkAsGarbage();
				};

				TestNull(TEXT("UEntityWorldMetaData::Get(GameWorld)"), UEntityWorldMetaData::Get(GameWorld));
			});

			It("ReturnsNullForNullWorld", [this]()
			{
				TestNull(TEXT("UEntityWorldMetaData::Get(nullptr)"), UEntityWorldMetaData::Get(nullptr));
			});

			// Structural invariants of the store, independent of the map's content
			It("StoreIsConsistentAfterRefresh", [this]()
			{
				UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
				UEntityWorldMetaData* MetaData = UEntityWorldMetaData::Get(EditorWorld);
				if (!TestNotNull(TEXT("UEntityWorldMetaData::Get(EditorWorld)"), MetaData))
				{
					return;
				}

				MetaData->Refresh();
				TestStoreInvariants(MetaData->GetStore());
			});

			It("RecognizesThePackagesOfItsWorld", [this]()
			{
				UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
				UEntityWorldMetaData* MetaData = UEntityWorldMetaData::Get(EditorWorld);
				if (!EditorWorld || !MetaData)
				{
					AddError(TEXT("No editor world with UEntityWorldMetaData"));
					return;
				}

				const FString WorldPackageName = EditorWorld->GetPackage()->GetName();
				TestTrue(TEXT("The world package"), MetaData->IsWorldEntityPackage(FName(WorldPackageName)));
				TestTrue(TEXT("An external entity package under the world's folder"),
					MetaData->IsWorldEntityPackage(FName(WorldPackageName + TEXT("/Entity/Child"))));
				TestFalse(TEXT("A sibling package sharing the name as a prefix"),
					MetaData->IsWorldEntityPackage(FName(WorldPackageName + TEXT("_Other"))));
				TestFalse(TEXT("No package"), MetaData->IsWorldEntityPackage(NAME_None));
			});
		});

		// SceneGraph.EntityMetaData.Enabled set at run time creates and removes the subsystems (UE::EntityMetaData::OnEnabledChanged). A subsystem
		// made on top of the world metadata tests its own part with its own code
		Describe("Enabled", [this]()
		{
			// Turned on: the class metadata and the world metadata of every editor world, each world read once. Turned off: the listeners hear it
			// while the world metadata still exists, and both are gone
			It("CreatesAndRemovesTheSubsystemsAtRunTime", [this]()
			{
				UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
				if (!TestNotNull(TEXT("Editor world"), EditorWorld))
				{
					return;
				}
				UE::EntityMetaData::Tests::Utils::FScopedBoolCVar Enabled(UE::EntityMetaData::Tests::Utils::SettingNames::MetaDataEnabled, false);
				if (!Enabled.CheckApplied(*this))
				{
					return;
				}
				TestNull(TEXT("Off: no class metadata"), UEntityClassMetaData::Get());
				TestNull(TEXT("Off: no world metadata"), UEntityWorldMetaData::Get(EditorWorld));

				int32 NumEnabledEvents = 0;
				int32 NumDisabledEvents = 0;
				bool bWorldMetaDataWhenDisabled = false;
				const FDelegateHandle EnabledHandle = OnEnabledChanged().AddLambda([&NumEnabledEvents, &NumDisabledEvents, &bWorldMetaDataWhenDisabled, EditorWorld](bool bInEnabled)
				{
					++(bInEnabled ? NumEnabledEvents : NumDisabledEvents);
					bWorldMetaDataWhenDisabled = bWorldMetaDataWhenDisabled || (!bInEnabled && UEntityWorldMetaData::Get(EditorWorld) != nullptr);
				});
				ON_SCOPE_EXIT
				{
					OnEnabledChanged().Remove(EnabledHandle);
				};

				const int64 RefreshesBefore = UE::EntityMetaData::Tests::Hooks::GetWorkCounts().NumWorldRefreshes;
				Enabled.Variable->Set(true, ECVF_SetByCode);
				TestEqual(TEXT("On: one OnEnabledChanged"), NumEnabledEvents, 1);
				TestNotNull(TEXT("On: the class metadata"), UEntityClassMetaData::Get());
				TestNotNull(TEXT("On: the world metadata"), UEntityWorldMetaData::Get(EditorWorld));
				int32 NumWorldMetaData = 0;
				for (const FWorldContext& Context : GEditor->GetWorldContexts())
				{
					NumWorldMetaData += UEntityWorldMetaData::Get(Context.World()) != nullptr ? 1 : 0;
				}
				TestEqual(TEXT("On: each world metadata read its world once"), UE::EntityMetaData::Tests::Hooks::GetWorkCounts().NumWorldRefreshes - RefreshesBefore, int64(NumWorldMetaData));

				Enabled.Variable->Set(false, ECVF_SetByCode);
				TestEqual(TEXT("Off: one OnEnabledChanged"), NumDisabledEvents, 1);
				TestTrue(TEXT("Off: the listeners heard it while the world metadata existed"), bWorldMetaDataWhenDisabled);
				TestNull(TEXT("Off: no class metadata again"), UEntityClassMetaData::Get());
				TestNull(TEXT("Off: no world metadata again"), UEntityWorldMetaData::Get(EditorWorld));
			});
		});

		// A saved package is gathered from its objects: the entities and metadata a read of its file would give
		// Stores are built from hand-made package contents, so the cases are independent of any file on disk
		Describe("FEntityMetaDataStore", [this]()
		{
			It("BuildsTheTreeWhateverTheEntityOrder", [this]()
			{
				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, BPath);
				AddEntity(World, LevelPath);
				AddEntity(World, APath);

				FEntityMetaDataStore Store;
				FEntityMetaDataChanges Changes;
				Store.ApplyPackage(World, &Changes);

				TestEqual(TEXT("Three entities"), Store.Num(), 3);
				TestEqual(TEXT("One root"), Store.NumRoots(), 1);
				TestEqual(TEXT("Three added"), Changes.Added.Num(), 3);
				const FEntityMetaDataId Level = Store.FindEntity(FSoftObjectPath(LevelPath));
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));
				const FEntityMetaDataId B = Store.FindEntity(FSoftObjectPath(BPath));
				TestEqual(TEXT("A under the level entity"), Store.GetParent(A), Level);
				TestEqual(TEXT("B under A"), Store.GetParent(B), A);
				TestEqual(TEXT("Owned by the world package"), Store.GetPackageName(B), FName(WorldPackage));
				TestStoreInvariants(Store);
			});

			// A listener only adds announcements: the store and the reported changes are the same without one
			It("BuildsTheSameStoreWithOrWithoutAListener", [this]()
			{
				// X arrives before its ancestors, then the world package takes it over and lists A twice; N comes last
				FPackageContents External = MakeContents(ExternalPackage);
				AddMetadata(AddEntity(External, XPath, /*bExternalPackage*/ true), MakeTransformMetadata(MakeTranslation(5.0)));
				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, BPath);
				AddEntity(World, LevelPath);
				AddMetadata(AddEntity(World, APath), MakeTransformMetadata(MakeTranslation(1.0)));
				AddMetadata(AddEntity(World, APath), MakeTransformMetadata(MakeTranslation(2.0)));
				AddMetadata(AddEntity(World, XPath), MakeTransformMetadata(MakeTranslation(6.0)));
				FPackageContents Other = MakeContents(TEXT("/Temp/EntityMetaDataTest/N"));
				AddEntity(Other, NXPath, /*bExternalPackage*/ true);
				AddEntity(Other, NPath, /*bExternalPackage*/ true);

				FEntityMetaDataStore Silent;
				FEntityMetaDataStore Listened;
				int32 NumAnnounced = 0;
				Listened.OnChanging().AddLambda([&NumAnnounced](const FEntityMetaDataStore&, const FEntityMetaDataPendingChanges&)
				{
					++NumAnnounced;
				});
				for (const FPackageContents* Contents : { &External, &World, &Other })
				{
					FEntityMetaDataChanges SilentChanges;
					FEntityMetaDataChanges ListenedChanges;
					Silent.ApplyPackage(*Contents, &SilentChanges);
					Listened.ApplyPackage(*Contents, &ListenedChanges);
					const FString Package = Contents->PackageName.ToString();
					TestEqual(*(TEXT("Same added ids: ") + Package), SilentChanges.Added, ListenedChanges.Added);
					TestEqual(*(TEXT("Same updated ids: ") + Package), SilentChanges.Updated, ListenedChanges.Updated);
					TestEqual(*(TEXT("Same reparented ids: ") + Package), SilentChanges.Reparented, ListenedChanges.Reparented);
					TestTrue(*(TEXT("Nothing removed: ") + Package), SilentChanges.Removed.IsEmpty() && ListenedChanges.Removed.IsEmpty());
				}
				TestTrue(TEXT("The listened store announced its changes"), NumAnnounced > 0);

				TestEqual(TEXT("Same number of entities"), Silent.Num(), Listened.Num());
				TestEqual(TEXT("Same number of roots"), Silent.NumRoots(), Listened.NumRoots());
				for (const TCHAR* Path : { LevelPath, APath, BPath, XPath, NPath, NXPath })
				{
					const FEntityMetaDataId SilentId = Silent.FindEntity(FSoftObjectPath(Path));
					const FEntityMetaDataId ListenedId = Listened.FindEntity(FSoftObjectPath(Path));
					if (!TestTrue(*FString::Printf(TEXT("%s is in both"), Path), SilentId.IsSet() && ListenedId.IsSet()))
					{
						continue;
					}
					TestEqual(*FString::Printf(TEXT("Same id for %s"), Path), SilentId, ListenedId);
					TestEqual(*FString::Printf(TEXT("Same parent for %s"), Path), Silent.GetParent(SilentId), Listened.GetParent(ListenedId));
					TestEqual(*FString::Printf(TEXT("Same package for %s"), Path), Silent.GetPackageName(SilentId), Listened.GetPackageName(ListenedId));
					TestEqual(*FString::Printf(TEXT("Same transform for %s"), Path), GetTranslation(Silent, SilentId), GetTranslation(Listened, ListenedId));
				}
				TestEqual(TEXT("The first A wins"), GetTranslation(Silent, Silent.FindEntity(FSoftObjectPath(APath))), 1.0);
				TestEqual(TEXT("The world package took X over"), Silent.GetPackageName(Silent.FindEntity(FSoftObjectPath(XPath))), FName(WorldPackage));
				TestEqual(TEXT("X under A"), Silent.GetParent(Silent.FindEntity(FSoftObjectPath(XPath))), Silent.FindEntity(FSoftObjectPath(APath)));
				TestEqual(TEXT("NX under N"), Silent.GetParent(Silent.FindEntity(FSoftObjectPath(NXPath))), Silent.FindEntity(FSoftObjectPath(NPath)));

				TArray<FEntityMetaDataDiff> Diffs;
				CompareStores(Silent, Listened, FCompareOptions(), Diffs);
				TestEqual(TEXT("CompareStores finds no difference"), Diffs.Num(), 0);
				TestStoreInvariants(Silent);
				TestStoreInvariants(Listened);
			});

			It("UpdatesChangedEntitiesInPlace", [this]()
			{
				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddMetadata(AddEntity(World, APath), MakeTransformMetadata(MakeTranslation(1.0)));
				AddMetadata(AddEntity(World, BPath), MakeTransformMetadata(MakeTranslation(2.0)));

				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));
				const FEntityMetaDataId B = Store.FindEntity(FSoftObjectPath(BPath));

				FEntityMetaDataChanges Unchanged;
				Store.ApplyPackage(World, &Unchanged);
				TestTrue(TEXT("Saving the same content changes nothing"), Unchanged.IsEmpty());

				World.Entities[1].Metadata[0].Value = FInstancedStruct::Make(MakeTransformMetadata(MakeTranslation(10.0)));
				FEntityMetaDataChanges Changes;
				Store.ApplyPackage(World, &Changes);
				TestEqual(TEXT("Only A is updated"), Changes.Updated, TArray<FEntityMetaDataId>{ A });
				TestTrue(TEXT("Nothing added, reparented or removed"), Changes.Added.IsEmpty() && Changes.Reparented.IsEmpty() && Changes.Removed.IsEmpty());
				TestTrue(TEXT("Ids survive the update"), Store.IsValid(A) && Store.IsValid(B));
				TestEqual(TEXT("A has its new transform"), GetTranslation(Store, A), 10.0);
				TestEqual(TEXT("B keeps its transform"), GetTranslation(Store, B), 2.0);
				TestStoreInvariants(Store);
			});

			It("RemovesEntitiesThePackageNoLongerSaves", [this]()
			{
				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddMetadata(AddEntity(World, APath), MakeTransformMetadata(MakeTranslation(1.0)));
				AddMetadata(AddEntity(World, BPath), MakeTransformMetadata(MakeTranslation(2.0)));

				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));
				const FEntityMetaDataId B = Store.FindEntity(FSoftObjectPath(BPath));

				World.Entities.RemoveAt(1);
				FEntityMetaDataChanges Changes;
				Store.ApplyPackage(World, &Changes);
				TestEqual(TEXT("A is removed"), Changes.Removed, TArray<FEntityMetaDataId>{ A });
				TestFalse(TEXT("A's id is invalid"), Store.IsValid(A));
				TestFalse(TEXT("A's path is unknown"), Store.FindEntity(FSoftObjectPath(APath)).IsSet());
				TestTrue(TEXT("B survives"), Store.IsValid(B));
				TestEqual(TEXT("B hangs under the level entity"), Store.GetParent(B), Store.FindEntity(FSoftObjectPath(LevelPath)));
				TestEqual(TEXT("B keeps its metadata struct after A's was removed from the pool"), GetTranslation(Store, B), 2.0);
				TestEqual(TEXT("One metadata struct left"), Store.NumMetadataStructs(), 1);

				FEntityMetaDataChanges Removed;
				Store.RemovePackage(FName(WorldPackage), &Removed);
				TestEqual(TEXT("Removing the package removes the rest"), Removed.Removed.Num(), 2);
				TestEqual(TEXT("Empty store"), Store.Num(), 0);
				TestEqual(TEXT("No metadata"), Store.NumMetadataStructs(), 0);
				TestFalse(TEXT("The package owns nothing"), Store.HasPackage(FName(WorldPackage)));
			});

			// A new external child saved before the world package that adds its parent
			It("AttachesAnExternalChildWhenItsParentArrives", [this]()
			{
				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);

				FPackageContents External = MakeContents(ExternalPackage);
				AddEntity(External, XPath, /*bExternalPackage*/ true);
				Store.ApplyPackage(External);
				const FEntityMetaDataId X = Store.FindEntity(FSoftObjectPath(XPath));
				TestEqual(TEXT("X hangs under the nearest present ancestor"), Store.GetParent(X), Store.FindEntity(FSoftObjectPath(LevelPath)));

				AddEntity(World, APath);
				FEntityMetaDataChanges Changes;
				Store.ApplyPackage(World, &Changes);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));
				TestEqual(TEXT("A is added"), Changes.Added, TArray<FEntityMetaDataId>{ A });
				TestEqual(TEXT("X is reparented"), Changes.Reparented, TArray<FEntityMetaDataId>{ X });
				TestEqual(TEXT("X moves under A"), Store.GetParent(X), A);
				TestEqual(TEXT("X stays owned by its own package"), Store.GetPackageName(X), FName(ExternalPackage));
				TestStoreInvariants(Store);

				// The parent goes away first, then the child's package is deleted
				World.Entities.RemoveAt(1);
				FEntityMetaDataChanges ParentRemoved;
				Store.ApplyPackage(World, &ParentRemoved);
				TestEqual(TEXT("X is reparented again"), ParentRemoved.Reparented, TArray<FEntityMetaDataId>{ X });
				TestEqual(TEXT("X is back under the level entity"), Store.GetParent(X), Store.FindEntity(FSoftObjectPath(LevelPath)));

				FEntityMetaDataChanges ChildRemoved;
				Store.RemovePackage(FName(ExternalPackage), &ChildRemoved);
				TestEqual(TEXT("X is removed with its package"), ChildRemoved.Removed, TArray<FEntityMetaDataId>{ X });
				TestEqual(TEXT("Only the level entity is left"), Store.Num(), 1);
				TestStoreInvariants(Store);
			});

			// Externalizing an entity: its new package and the world package report in either order
			It("MovesAnEntityBetweenPackages", [this]()
			{
				for (const bool bExternalFirst : { true, false })
				{
					FPackageContents World = MakeContents(WorldPackage);
					AddEntity(World, LevelPath);
					AddEntity(World, APath);
					AddMetadata(AddEntity(World, XPath), MakeTransformMetadata(MakeTranslation(3.0)));
					FEntityMetaDataStore Store;
					Store.ApplyPackage(World);

					FPackageContents External = MakeContents(ExternalPackage);
					AddMetadata(AddEntity(External, XPath, /*bExternalPackage*/ true), MakeTransformMetadata(MakeTranslation(3.0)));
					World.Entities.RemoveAt(2);

					if (bExternalFirst)
					{
						const FEntityMetaDataId X = Store.FindEntity(FSoftObjectPath(XPath));
						FEntityMetaDataChanges Changes;
						Store.ApplyPackage(External, &Changes);
						TestEqual(TEXT("X is updated in place"), Changes.Updated, TArray<FEntityMetaDataId>{ X });
						FEntityMetaDataChanges WorldChanges;
						Store.ApplyPackage(World, &WorldChanges);
						TestTrue(TEXT("The world package no longer owns X"), WorldChanges.IsEmpty());
						TestTrue(TEXT("X keeps its id"), Store.IsValid(X));
					}
					else
					{
						Store.ApplyPackage(World);
						TestFalse(TEXT("X is gone until its package reports"), Store.FindEntity(FSoftObjectPath(XPath)).IsSet());
						Store.ApplyPackage(External);
					}

					const FEntityMetaDataId X = Store.FindEntity(FSoftObjectPath(XPath));
					if (TestTrue(TEXT("X is present"), X.IsSet()))
					{
						TestEqual(TEXT("X is owned by its own package"), Store.GetPackageName(X), FName(ExternalPackage));
						TestTrue(TEXT("X is saved externally"), static_cast<bool>(Store.GetRecord(X).bExternalPackage));
						TestEqual(TEXT("X under A"), Store.GetParent(X), Store.FindEntity(FSoftObjectPath(APath)));
						TestEqual(TEXT("X keeps its metadata struct"), GetTranslation(Store, X), 3.0);
					}
					TestStoreInvariants(Store);
				}
			});

			// Record ids follow object paths: an entity whose path changes inside its package is a new record, whatever moved it
			It("GivesNewIdsToAReparentedSubtreeOfOnePackage", [this]()
			{
				// A.B (with its child A.B.C) is moved under N in the same package: B and C get new paths
				static const TCHAR* const CUnderAPath = TEXT("/Temp/EntityMetaDataTest.EntityMetaDataTest:PersistentLevel.LevelEntity.A.B.C");
				static const TCHAR* const BUnderNPath = TEXT("/Temp/EntityMetaDataTest.EntityMetaDataTest:PersistentLevel.LevelEntity.N.B");
				static const TCHAR* const CUnderNPath = TEXT("/Temp/EntityMetaDataTest.EntityMetaDataTest:PersistentLevel.LevelEntity.N.B.C");
				FPackageContents Before = MakeContents(WorldPackage);
				for (const TCHAR* Path : { LevelPath, APath, BPath, CUnderAPath, NPath })
				{
					AddEntity(Before, Path);
				}
				FEntityMetaDataStore Store;
				Store.ApplyPackage(Before);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));
				const FEntityMetaDataId B = Store.FindEntity(FSoftObjectPath(BPath));
				const FEntityMetaDataId C = Store.FindEntity(FSoftObjectPath(CUnderAPath));

				FPackageContents After = MakeContents(WorldPackage);
				for (const TCHAR* Path : { LevelPath, APath, NPath, BUnderNPath, CUnderNPath })
				{
					AddEntity(After, Path);
				}
				FEntityMetaDataChanges Changes;
				Store.ApplyPackage(After, &Changes);
				const FEntityMetaDataId NewB = Store.FindEntity(FSoftObjectPath(BUnderNPath));
				const FEntityMetaDataId NewC = Store.FindEntity(FSoftObjectPath(CUnderNPath));
				TestTrue(TEXT("B and C are removed under their old ids"), Changes.Removed.Num() == 2 && Changes.Removed.Contains(B) && Changes.Removed.Contains(C));
				TestTrue(TEXT("B and C are added under new ids"), Changes.Added.Num() == 2 && Changes.Added.Contains(NewB) && Changes.Added.Contains(NewC) && NewB != B && NewC != C);
				TestTrue(TEXT("Nothing is reported reparented or updated"), Changes.Reparented.IsEmpty() && Changes.Updated.IsEmpty());
				TestTrue(TEXT("The old ids are invalid"), !Store.IsValid(B) && !Store.IsValid(C));
				TestTrue(TEXT("A, which did not move, keeps its id"), Store.IsValid(A) && Store.FindEntity(FSoftObjectPath(APath)) == A);
				TestStoreInvariants(Store);
			});

			It("GivesNewIdsToARenamedSubtreeOfOnePackage", [this]()
			{
				// A (with its child A.B) is renamed A2: both get new paths
				static const TCHAR* const A2Path = TEXT("/Temp/EntityMetaDataTest.EntityMetaDataTest:PersistentLevel.LevelEntity.A2");
				static const TCHAR* const BUnderA2Path = TEXT("/Temp/EntityMetaDataTest.EntityMetaDataTest:PersistentLevel.LevelEntity.A2.B");
				FPackageContents Before = MakeContents(WorldPackage);
				for (const TCHAR* Path : { LevelPath, APath, BPath })
				{
					AddEntity(Before, Path);
				}
				FEntityMetaDataStore Store;
				Store.ApplyPackage(Before);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));
				const FEntityMetaDataId B = Store.FindEntity(FSoftObjectPath(BPath));

				FPackageContents After = MakeContents(WorldPackage);
				for (const TCHAR* Path : { LevelPath, A2Path, BUnderA2Path })
				{
					AddEntity(After, Path);
				}
				FEntityMetaDataChanges Changes;
				Store.ApplyPackage(After, &Changes);
				const FEntityMetaDataId A2 = Store.FindEntity(FSoftObjectPath(A2Path));
				const FEntityMetaDataId NewB = Store.FindEntity(FSoftObjectPath(BUnderA2Path));
				TestTrue(TEXT("A and A.B are removed under their old ids"), Changes.Removed.Num() == 2 && Changes.Removed.Contains(A) && Changes.Removed.Contains(B));
				TestTrue(TEXT("A2 and A2.B are added under new ids"), Changes.Added.Num() == 2 && Changes.Added.Contains(A2) && Changes.Added.Contains(NewB) && A2 != A && NewB != B);
				TestTrue(TEXT("Nothing is reported reparented or updated"), Changes.Reparented.IsEmpty() && Changes.Updated.IsEmpty());
				TestTrue(TEXT("The old ids are invalid"), !Store.IsValid(A) && !Store.IsValid(B));
				TestStoreInvariants(Store);
			});

			// A record removed with its package and added again by the same package is a new record: its slot may be reused, never its serial
			It("GivesANewIdToAPackageRemovedThenAppliedAgain", [this]()
			{
				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddEntity(World, APath);
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId Level = Store.FindEntity(FSoftObjectPath(LevelPath));
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));

				Store.RemovePackage(FName(WorldPackage));
				FEntityMetaDataChanges Changes;
				Store.ApplyPackage(World, &Changes);
				const FEntityMetaDataId NewLevel = Store.FindEntity(FSoftObjectPath(LevelPath));
				const FEntityMetaDataId NewA = Store.FindEntity(FSoftObjectPath(APath));
				TestTrue(TEXT("Both are added again under new ids"), Changes.Added.Num() == 2 && NewLevel != Level && NewA != A);
				TestTrue(TEXT("The old ids stay invalid"), !Store.IsValid(Level) && !Store.IsValid(A));
				// The two slots the removal freed are the ones the two records added again take
				const TSet<int32> SlotsBefore = { Level.Index, A.Index };
				const TSet<int32> SlotsAfter = { NewLevel.Index, NewA.Index };
				TestTrue(TEXT("The freed slots are reused"), SlotsBefore.Num() == 2 && SlotsAfter.Num() == 2 && SlotsAfter.Includes(SlotsBefore));
				const auto SerialBefore = [&Level, &A](int32 InSlot) { return InSlot == Level.Index ? Level.Serial : A.Serial; };
				TestTrue(TEXT("The level entity's reused slot has a new serial"), NewLevel.Serial != SerialBefore(NewLevel.Index));
				TestTrue(TEXT("A's reused slot has a new serial"), NewA.Serial != SerialBefore(NewA.Index));
				TestStoreInvariants(Store);
			});

			// Bringing an external entity back into the world package: whether its id survives depends on which change reaches the store first
			It("KeepsTheIdOfAnInternalizedEntityOnlyWhenTheWorldPackageArrivesFirst", [this]()
			{
				for (const bool bWorldFirst : { true, false })
				{
					const FString Label = bWorldFirst ? TEXT("World package first") : TEXT("Deletion first");
					FPackageContents World = MakeContents(WorldPackage);
					AddEntity(World, LevelPath);
					AddEntity(World, APath);
					FPackageContents External = MakeContents(ExternalPackage);
					AddEntity(External, XPath, /*bExternalPackage*/ true);
					FEntityMetaDataStore Store;
					Store.ApplyPackage(World);
					Store.ApplyPackage(External);
					const FEntityMetaDataId X = Store.FindEntity(FSoftObjectPath(XPath));

					// The world package now saves X itself; X's own package is deleted
					AddEntity(World, XPath);
					FEntityMetaDataChanges First;
					FEntityMetaDataChanges Second;
					if (bWorldFirst)
					{
						Store.ApplyPackage(World, &First);
						Store.RemovePackage(FName(ExternalPackage), &Second);
						TestEqual(*(Label + TEXT(": X is updated in place")), First.Updated, TArray<FEntityMetaDataId>{ X });
						TestTrue(*(Label + TEXT(": the deletion finds nothing left in X's old package")), Second.IsEmpty());
						TestTrue(*(Label + TEXT(": X keeps its id")), Store.IsValid(X) && Store.FindEntity(FSoftObjectPath(XPath)) == X);
					}
					else
					{
						Store.RemovePackage(FName(ExternalPackage), &First);
						Store.ApplyPackage(World, &Second);
						const FEntityMetaDataId NewX = Store.FindEntity(FSoftObjectPath(XPath));
						TestEqual(*(Label + TEXT(": the deletion removes X")), First.Removed, TArray<FEntityMetaDataId>{ X });
						TestEqual(*(Label + TEXT(": the world package adds X again")), Second.Added, TArray<FEntityMetaDataId>{ NewX });
						TestTrue(*(Label + TEXT(": under a new id")), NewX.IsSet() && NewX != X && !Store.IsValid(X));
					}
					const FEntityMetaDataId FinalX = Store.FindEntity(FSoftObjectPath(XPath));
					if (TestTrue(*(Label + TEXT(": X is in the store")), Store.IsValid(FinalX)))
					{
						TestEqual(*(Label + TEXT(": X is owned by the world package")), Store.GetPackageName(FinalX), FName(WorldPackage));
					}
					TestStoreInvariants(Store);
				}
			});

			// A reset clears the records but keeps the store's serial counter, so an id taken before it never names a record after it
			It("InvalidatesIdsTakenBeforeAReset", [this]()
			{
				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddEntity(World, APath);
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));

				Store.Reset();
				TestFalse(TEXT("After the reset, A's id is invalid"), Store.IsValid(A));
				Store.ApplyPackage(World);
				const FEntityMetaDataId NewA = Store.FindEntity(FSoftObjectPath(APath));
				TestTrue(TEXT("The same package read again: A has a new id"), NewA.IsSet() && NewA != A);
				TestFalse(TEXT("The id taken before the reset is still invalid, its slot reused or not"), Store.IsValid(A));
				TestStoreInvariants(Store);
			});

			// An entity moved to its own package, the old package applied first: removed in one change set, added in a later one, a new id
			It("GivesANewIdToAMovedEntityWhenTheOldPackageArrivesFirst", [this]()
			{
				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddEntity(World, APath);
				AddEntity(World, XPath);
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId X = Store.FindEntity(FSoftObjectPath(XPath));

				World.Entities.RemoveAt(2);
				FPackageContents External = MakeContents(ExternalPackage);
				AddEntity(External, XPath, /*bExternalPackage*/ true);
				FEntityMetaDataChanges OldPackage;
				Store.ApplyPackage(World, &OldPackage);
				TestEqual(TEXT("The old package's change set removes X"), OldPackage.Removed, TArray<FEntityMetaDataId>{ X });
				TestTrue(TEXT("and adds nothing"), OldPackage.Added.IsEmpty());
				TestFalse(TEXT("X is absent between the two"), Store.FindEntity(FSoftObjectPath(XPath)).IsSet());
				FEntityMetaDataChanges NewPackage;
				Store.ApplyPackage(External, &NewPackage);
				const FEntityMetaDataId NewX = Store.FindEntity(FSoftObjectPath(XPath));
				TestEqual(TEXT("The new package's change set adds X"), NewPackage.Added, TArray<FEntityMetaDataId>{ NewX });
				TestTrue(TEXT("and removes nothing"), NewPackage.Removed.IsEmpty());
				TestTrue(TEXT("X has a new id"), NewX.IsSet() && NewX != X && !Store.IsValid(X));
				TestStoreInvariants(Store);
			});

			It("KeepsMetadataRightThroughPoolCompaction", [this]()
			{
				// Entity Index carries a transform translated by Index + Offset and a second metadata struct of another type
				constexpr int32 NumEntities = 32;
				auto MakeWorld = [](TFunctionRef<bool(int32 Index)> Keep, double Offset)
				{
					FPackageContents World = MakeContents(WorldPackage);
					AddEntity(World, LevelPath);
					for (int32 Index = 0; Index < NumEntities; ++Index)
					{
						if (Keep(Index))
						{
							FPackageEntity& Entity = AddEntity(World, *FString::Printf(TEXT("%s.E%d"), LevelPath, Index));
							AddMetadata(Entity, MakeTransformMetadata(MakeTranslation(Index + Offset)));
							AddMetadata(Entity, FMeshBuildSettings());
						}
					}
					return World;
				};
				auto KeepAll = [](int32 Index)
				{
					return true;
				};
				auto KeepSurvivors = [](int32 Index)
				{
					return Index % 3 != 0;
				};

				// Drop every third entity, then give the survivors new transforms
				FEntityMetaDataStore Store;
				Store.ApplyPackage(MakeWorld(KeepAll, 0.0));
				Store.ApplyPackage(MakeWorld(KeepSurvivors, 0.0));
				Store.ApplyPackage(MakeWorld(KeepSurvivors, 100.0));

				int32 NumSurvivors = 0;
				for (int32 Index = 0; Index < NumEntities; ++Index)
				{
					const FEntityMetaDataId Id = Store.FindEntity(FSoftObjectPath(FString::Printf(TEXT("%s.E%d"), LevelPath, Index)));
					if (!KeepSurvivors(Index))
					{
						TestFalse(TEXT("Removed entity is gone"), Id.IsSet());
					}
					else if (TestTrue(TEXT("Surviving entity is present"), Id.IsSet()))
					{
						++NumSurvivors;
						TestEqual(TEXT("Surviving entity has its own transform"), GetTranslation(Store, Id), Index + 100.0);
						TestNotNull(TEXT("Surviving entity keeps its other metadata struct"), Store.FindMetadata<FMeshBuildSettings>(Id));
					}
				}
				TestEqual(TEXT("Survivors and the level entity"), Store.Num(), NumSurvivors + 1);
				TestEqual(TEXT("Two metadata structs per survivor"), Store.NumMetadataStructs(), NumSurvivors * 2);
				TestStoreInvariants(Store);
			});

			// One save updates A, removes B and adds N, which adopts the external X saved under it earlier
			It("AnnouncesChangesBeforeApplyingThem", [this]()
			{
				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddMetadata(AddEntity(World, APath), MakeTransformMetadata(MakeTranslation(1.0)));
				AddEntity(World, BPath);
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				FPackageContents External = MakeContents(ExternalPackage);
				AddEntity(External, NXPath, /*bExternalPackage*/ true);
				Store.ApplyPackage(External);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));
				const FEntityMetaDataId B = Store.FindEntity(FSoftObjectPath(BPath));
				const FEntityMetaDataId X = Store.FindEntity(FSoftObjectPath(NXPath));

				FEntityMetaDataPendingChanges Announced;
				double TranslationWhenAnnounced = -1.0;
				Store.OnChanging().AddLambda([&Announced, &TranslationWhenAnnounced, A](const FEntityMetaDataStore& InStore, const FEntityMetaDataPendingChanges& Pending)
				{
					Announced = Pending;
					TranslationWhenAnnounced = GetTranslation(InStore, A);
				});

				World.Entities[1].Metadata[0].Value = FInstancedStruct::Make(MakeTransformMetadata(MakeTranslation(2.0)));
				World.Entities.RemoveAt(2);
				AddEntity(World, NPath);
				FEntityMetaDataChanges Changes;
				Store.ApplyPackage(World, &Changes);

				TestEqual(TEXT("A announced as updating"), Announced.Updating, TArray<FEntityMetaDataId>{ A });
				TestEqual(TEXT("B announced as removed"), Announced.Removing, TArray<FEntityMetaDataId>{ B });
				TestEqual(TEXT("X announced as reparented"), Announced.Reparenting, TArray<FEntityMetaDataId>{ X });
				TestEqual(TEXT("Listeners read the old values"), TranslationWhenAnnounced, 1.0);
				TestEqual(TEXT("The announcement matches what happened: updated"), Changes.Updated, Announced.Updating);
				TestEqual(TEXT("The announcement matches what happened: removed"), Changes.Removed, Announced.Removing);
				TestEqual(TEXT("The announcement matches what happened: reparented"), Changes.Reparented, Announced.Reparenting);
				TestEqual(TEXT("A has its new transform"), GetTranslation(Store, A), 2.0);

				Announced = FEntityMetaDataPendingChanges();
				Store.RemovePackage(FName(WorldPackage));
				TestEqual(TEXT("Removing the package announces its three entities"), Announced.Removing.Num(), 3);
				TestEqual(TEXT("and the external child that loses its parent"), Announced.Reparenting, TArray<FEntityMetaDataId>{ X });
			});

			// Reversed entity and metadata order, packages in the other order and a detour through an extra entity give other slots
			It("DumpsIdenticallyWhateverTheHistory", [this]()
			{
				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				FPackageEntity& EntityA = AddEntity(World, APath);
				AddMetadata(EntityA, MakeTransformMetadata(MakeTranslation(1.0)));
				AddMetadata(EntityA, FMeshBuildSettings());
				AddEntity(World, BPath);
				FPackageContents External = MakeContents(ExternalPackage);
				AddEntity(External, XPath, /*bExternalPackage*/ true);

				FEntityMetaDataStore First;
				First.ApplyPackage(World);
				First.ApplyPackage(External);

				FPackageContents Reversed = World;
				Algo::Reverse(Reversed.Entities);
				for (FPackageEntity& Entity : Reversed.Entities)
				{
					Algo::Reverse(Entity.Metadata);
				}
				FPackageContents Detour = World;
				AddEntity(Detour, NPath);
				FEntityMetaDataStore Second;
				Second.ApplyPackage(External);
				Second.ApplyPackage(Detour);
				Second.ApplyPackage(Reversed);

				TStringBuilder<1024> FirstDump;
				TStringBuilder<1024> SecondDump;
				DumpStore(First, TEXT("Test"), FirstDump);
				DumpStore(Second, TEXT("Test"), SecondDump);
				TestEqual(TEXT("Same contents, same dump"), FString(FirstDump.ToView()), FString(SecondDump.ToView()));
				TestTrue(TEXT("The dump lists the entities"), FirstDump.ToView().Contains(APath));
				TestTrue(TEXT("The dump gives the source of each package"), FirstDump.ToView().Contains(TEXT("read from disk")));
				TestFalse(TEXT("The removed detour entity is gone"), SecondDump.ToView().Contains(NPath));
			});

			It("ReportsRecordsMarkedUpdated", [this]()
			{
				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddEntity(World, APath);
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));

				FEntityMetaDataPendingChanges Announced;
				Store.OnChanging().AddLambda([&Announced](const FEntityMetaDataStore& InStore, const FEntityMetaDataPendingChanges& Pending)
				{
					Announced = Pending;
				});
				FEntityMetaDataChanges Changes;
				Store.MarkUpdated({ A, A, FEntityMetaDataId() }, &Changes);
				TestEqual(TEXT("Announced once, invalid ids dropped"), Announced.Updating, TArray<FEntityMetaDataId>{ A });
				TestEqual(TEXT("Reported as updated"), Changes.Updated, TArray<FEntityMetaDataId>{ A });
			});

			// An OnChanging listener that resets the store or composes it is refused, with an ensure (met once per session): the store stays as it
			// was, so the announced change is made on the records it announced. Class metadata exists, so that a refused compose is told apart
			// from one that finds no class metadata: nothing is composed during the broadcast
			It("RefusesResetAndComposeFromOnChanging", [this]()
			{
				const UE::EntityMetaData::Tests::Utils::FScopedMetaDataEnabled MetaDataEnabled;
				if (!MetaDataEnabled.CheckApplied(*this) || !TestNotNull(TEXT("Class metadata"), UEntityClassMetaData::Get()))
				{
					return;
				}
				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddEntity(World, APath);
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));
				const int32 NumBefore = Store.Num();
				int32 NumWhenAnnounced = -1;
				bool bBroadcastingWhenAnnounced = false;
				int32 NumComposeDirtyBefore = -1;
				int32 NumComposeDirtyAfter = -1;
				int64 NumComposeCallsDuringBroadcast = -1;
				Store.OnChanging().AddLambda([this, &Store, A, &NumWhenAnnounced, &bBroadcastingWhenAnnounced, &NumComposeDirtyBefore, &NumComposeDirtyAfter, &NumComposeCallsDuringBroadcast](const FEntityMetaDataStore& InStore, const FEntityMetaDataPendingChanges& Pending)
				{
					bBroadcastingWhenAnnounced = InStore.IsBroadcastingChanging();
					{
						UE::EntityMetaData::Tests::FExpectedEnsureScope ExpectedEnsure(*this, TEXT("FEntityMetaDataStore::Reset from an OnChanging listener"));
						Store.Reset();
					}
					NumComposeDirtyBefore = InStore.NumComposeDirty();
					const UE::EntityMetaData::Tests::Hooks::FWorkCounts& Counts = UE::EntityMetaData::Tests::Hooks::GetWorkCounts();
					const int64 CallsBefore = Counts.NumComposeCalls + Counts.NumComposeBatches;
					{
						UE::EntityMetaData::Tests::FExpectedEnsureScope ExpectedEnsure(*this, TEXT("Compose::ComposeDirtyEntities from an OnChanging listener"));
						UE::EntityMetaData::Compose::ComposeDirtyEntities(UEntityClassMetaData::Get(), Store);
					}
					{
						UE::EntityMetaData::Tests::FExpectedEnsureScope ExpectedEnsure(*this, TEXT("Tests::Hooks::ComposeEntity from an OnChanging listener"));
						UE::EntityMetaData::Tests::Hooks::ComposeEntity(A, UEntityClassMetaData::Get(), Store);
					}
					NumComposeCallsDuringBroadcast = Counts.NumComposeCalls + Counts.NumComposeBatches - CallsBefore;
					NumComposeDirtyAfter = InStore.NumComposeDirty();
					NumWhenAnnounced = InStore.Num();
				});
				FEntityMetaDataChanges Changes;
				Store.MarkUpdated({ A }, &Changes);
				TestTrue(TEXT("The store says it is broadcasting OnChanging"), bBroadcastingWhenAnnounced);
				TestFalse(TEXT("Not broadcasting after"), Store.IsBroadcastingChanging());
				TestTrue(TEXT("The store had records to compose during the broadcast"), NumComposeDirtyBefore > 0);
				TestEqual(TEXT("ComposeDirtyEntities and ComposeEntity refused: nothing composed during the broadcast"), NumComposeCallsDuringBroadcast, int64(0));
				TestEqual(TEXT("ComposeDirtyEntities and ComposeEntity refused: every record still to compose"), NumComposeDirtyAfter, NumComposeDirtyBefore);
				TestEqual(TEXT("Reset refused: every record kept during the broadcast"), NumWhenAnnounced, NumBefore);
				TestEqual(TEXT("Every record kept after"), Store.Num(), NumBefore);
				TestTrue(TEXT("The announced change is made"), Store.IsValid(A) && Changes.Updated == TArray<FEntityMetaDataId>{ A });
			});

			It("ReplacesObjectReferences", [this]()
			{
				UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
				UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
				if (!Cube || !Sphere)
				{
					AddError(TEXT("No cube or sphere mesh"));
					return;
				}

				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddMetadata(AddEntity(World, APath), MakeTransformMetadata(FTransform::Identity, Cube));
				AddMetadata(AddEntity(World, BPath), MakeTransformMetadata(FTransform::Identity, Sphere));
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));
				const FEntityMetaDataId B = Store.FindEntity(FSoftObjectPath(BPath));

				const UObject* OriginWhenAnnounced = nullptr;
				Store.OnChanging().AddLambda([&OriginWhenAnnounced, A](const FEntityMetaDataStore& InStore, const FEntityMetaDataPendingChanges& Pending)
				{
					OriginWhenAnnounced = InStore.FindMetadata<FEntityMetaDataStoreTestValue>(A)->Origin.Get();
				});

				TMap<UObject*, UObject*> ReplacementMap;
				ReplacementMap.Add(Cube, Sphere);
				FEntityMetaDataChanges Changes;
				Store.ReplaceObjectReferences(ReplacementMap, &Changes);

				TestEqual(TEXT("Only A referenced the replaced object"), Changes.Updated, TArray<FEntityMetaDataId>{ A });
				TestTrue(TEXT("Announced with the old reference"), OriginWhenAnnounced == Cube);
				TestTrue(TEXT("A now references the replacement"), Store.FindMetadata<FEntityMetaDataStoreTestValue>(A)->Origin.Get() == Sphere);
				TestTrue(TEXT("B is untouched"), Store.FindMetadata<FEntityMetaDataStoreTestValue>(B)->Origin.Get() == Sphere);
			});

			It("IndexesTheObjectsItsMetadataReferences", [this]()
			{
				UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
				UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
				if (!Cube || !Sphere)
				{
					AddError(TEXT("No cube or sphere mesh"));
					return;
				}

				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddMetadata(AddEntity(World, APath), MakeTransformMetadata(FTransform::Identity, Cube));
				AddMetadata(AddEntity(World, BPath), MakeTransformMetadata(FTransform::Identity, Sphere));
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));
				const FEntityMetaDataId B = Store.FindEntity(FSoftObjectPath(BPath));
				TestEqual(TEXT("A references the cube"), GetReferencers(Store, Cube), TArray<FEntityMetaDataId>{ A });
				TestEqual(TEXT("B references the sphere"), GetReferencers(Store, Sphere), TArray<FEntityMetaDataId>{ B });
				TestEqual(TEXT("Two referenced objects"), Store.NumReferencedObjects(), 2);

				TMap<UObject*, UObject*> ReplacementMap;
				ReplacementMap.Add(Cube, Sphere);
				Store.ReplaceObjectReferences(ReplacementMap);
				TestEqual(TEXT("Replaced: both reference the sphere"), GetReferencers(Store, Sphere), TArray<FEntityMetaDataId>{ A, B });
				TestEqual(TEXT("Replaced: the cube is no longer referenced"), Store.NumReferencedObjects(), 1);

				// Replacing again finds the records through the updated index
				ReplacementMap.Reset();
				ReplacementMap.Add(Sphere, Cube);
				FEntityMetaDataChanges Changes;
				Store.ReplaceObjectReferences(ReplacementMap, &Changes);
				TestEqual(TEXT("Replaced back: both are updated"), Changes.Updated, TArray<FEntityMetaDataId>{ A, B });
				TestEqual(TEXT("Replaced back: both reference the cube"), GetReferencers(Store, Cube), TArray<FEntityMetaDataId>{ A, B });
				TestEqual(TEXT("Replaced back: the sphere is no longer referenced"), Store.NumReferencedObjects(), 1);

				// A package update: A drops its reference, B changes it
				World.Entities[1].Metadata[0].Value = FInstancedStruct::Make(MakeTransformMetadata(FTransform::Identity));
				World.Entities[2].Metadata[0].Value = FInstancedStruct::Make(MakeTransformMetadata(FTransform::Identity, Sphere));
				Store.ApplyPackage(World);
				TestEqual(TEXT("Updated: nothing references the cube"), GetReferencers(Store, Cube), TArray<FEntityMetaDataId>());
				TestEqual(TEXT("Updated: B references the sphere"), GetReferencers(Store, Sphere), TArray<FEntityMetaDataId>{ B });

				// B goes away and N takes its slot
				World.Entities.RemoveAt(2);
				Store.ApplyPackage(World);
				TestEqual(TEXT("Removed: nothing is referenced"), Store.NumReferencedObjects(), 0);
				AddMetadata(AddEntity(World, NPath), MakeTransformMetadata(FTransform::Identity, Cube));
				Store.ApplyPackage(World);
				const FEntityMetaDataId N = Store.FindEntity(FSoftObjectPath(NPath));
				TestEqual(TEXT("N reuses B's slot"), N.Index, B.Index);
				TestEqual(TEXT("Slot reuse: N references the cube"), GetReferencers(Store, Cube), TArray<FEntityMetaDataId>{ N });
				TestEqual(TEXT("Slot reuse: nothing references the sphere"), GetReferencers(Store, Sphere), TArray<FEntityMetaDataId>());

				ReplacementMap.Reset();
				ReplacementMap.Add(Cube, Sphere);
				Changes.Reset();
				Store.ReplaceObjectReferences(ReplacementMap, &Changes);
				TestEqual(TEXT("Slot reuse: only N is updated"), Changes.Updated, TArray<FEntityMetaDataId>{ N });
				TestTrue(TEXT("Slot reuse: N references the replacement"), Store.FindMetadata<FEntityMetaDataStoreTestValue>(N)->Origin.Get() == Sphere);

				Store.RemovePackage(FName(WorldPackage));
				TestEqual(TEXT("Removed package: nothing is referenced"), Store.NumReferencedObjects(), 0);
			});

			// What a construction script rerun broadcasts: a map of objects no metadata references
			It("TouchesNoRecordForAnUnrelatedReplacementMap", [this]()
			{
				UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
				UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
				if (!Cube || !Sphere)
				{
					AddError(TEXT("No cube or sphere mesh"));
					return;
				}

				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddMetadata(AddEntity(World, APath), MakeTransformMetadata(FTransform::Identity, Cube));
				AddMetadata(AddEntity(World, BPath), MakeTransformMetadata(FTransform::Identity));
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));
				const FEntityMetaDataId B = Store.FindEntity(FSoftObjectPath(BPath));

				int32 NumAnnounced = 0;
				Store.OnChanging().AddLambda([&NumAnnounced](const FEntityMetaDataStore&, const FEntityMetaDataPendingChanges&)
				{
					++NumAnnounced;
				});

				// Sphere set behind the store's back: only a visit of B's metadata could find it
				FEntityMetaDataStoreTestValue* BTransform = const_cast<FEntityMetaDataStoreTestValue*>(Store.FindMetadata<FEntityMetaDataStoreTestValue>(B));
				BTransform->Origin = Sphere;

				TMap<UObject*, UObject*> ReplacementMap;
				ReplacementMap.Add(Sphere, Cube);
				ReplacementMap.Add(GetTransientPackage(), Cube);
				FEntityMetaDataChanges Changes;
				Store.ReplaceObjectReferences(ReplacementMap, &Changes);

				TestTrue(TEXT("Nothing reported"), Changes.IsEmpty());
				TestEqual(TEXT("Nothing announced"), NumAnnounced, 0);
				TestTrue(TEXT("B's metadata was not visited"), BTransform->Origin.Get() == Sphere);
				TestTrue(TEXT("A is untouched"), Store.FindMetadata<FEntityMetaDataStoreTestValue>(A)->Origin.Get() == Cube);
				TestEqual(TEXT("The index is untouched"), GetReferencers(Store, Cube), TArray<FEntityMetaDataId>{ A });
				BTransform->Origin = nullptr;
			});

			// Weak and soft pointers are replaced too: weak ones are indexed, soft ones can resolve later and are always visited
			It("ReplacesWeakAndSoftReferences", [this]()
			{
				UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
				UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
				if (!Cube || !Sphere)
				{
					AddError(TEXT("No cube or sphere mesh"));
					return;
				}

				FSoftComponentReference SoftReference;
				SoftReference.OtherActor = FSoftObjectPath(Cube);
				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddMetadata(AddEntity(World, APath), FAssetCompileData(Cube));
				AddMetadata(AddEntity(World, BPath), SoftReference);
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));
				const FEntityMetaDataId B = Store.FindEntity(FSoftObjectPath(BPath));
				TestEqual(TEXT("Only the weak reference is indexed"), GetReferencers(Store, Cube), TArray<FEntityMetaDataId>{ A });

				TMap<UObject*, UObject*> ReplacementMap;
				ReplacementMap.Add(Cube, Sphere);
				FEntityMetaDataChanges Changes;
				Store.ReplaceObjectReferences(ReplacementMap, &Changes);
				TestEqual(TEXT("Both are updated"), Changes.Updated, TArray<FEntityMetaDataId>{ A, B });
				TestTrue(TEXT("The weak reference is replaced"), Store.FindMetadata<FAssetCompileData>(A)->Asset.Get() == Sphere);
				TestEqual(TEXT("The soft reference is replaced"), Store.FindMetadata<FSoftComponentReference>(B)->OtherActor.ToSoftObjectPath(), FSoftObjectPath(Sphere));
				TestEqual(TEXT("The index follows the weak reference"), GetReferencers(Store, Sphere), TArray<FEntityMetaDataId>{ A });
				TestEqual(TEXT("The cube is no longer referenced"), Store.NumReferencedObjects(), 1);
			});

			// Every way reflected properties hold a hard or weak reference
			It("ReplacesReferencesOfEveryPropertyKind", [this]()
			{
				constexpr int32 NumReferences = 14;
				const TArray<TStrongObjectPtr<UObject>> Old = MakeTestObjects(NumReferences + 2);
				const TArray<TStrongObjectPtr<UObject>> New = MakeTestObjects(NumReferences + 2);
				UClass* OldClass = UEntityMetaDataTestObject::StaticClass();
				UClass* NewClass = UPackage::StaticClass();

				FEntityMetaDataTestReferences References;
				References.Hard = Old[0].Get();
				References.Weak = Old[1].Get();
				References.Interface = Old[2].Get();
				References.Class = OldClass;
				References.StaticArray[0] = Old[3].Get();
				References.StaticArray[1] = Old[4].Get();
				References.Array = { Old[5].Get(), Old[6].Get() };
				References.Set.Add(Old[7].Get());
				References.Map.Add(Old[8].Get(), Old[9].Get());
				References.Optional = TObjectPtr<UObject>(Old[10].Get());
				References.Nested.Hard = Old[11].Get();
				References.Nested.Weak = Old[12].Get();
				References.NestedArray.AddDefaulted_GetRef().Hard = Old[13].Get();
				References.SoftPath = FSoftObjectPath(Old[14].Get());
				References.Skipped = Old[15].Get();

				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddMetadata(AddEntity(World, APath), References);
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));
				for (int32 Index = 0; Index < NumReferences; ++Index)
				{
					TestEqual(*FString::Printf(TEXT("A references object %d"), Index), GetReferencers(Store, Old[Index].Get()), TArray<FEntityMetaDataId>{ A });
				}
				TestEqual(TEXT("A references the class"), GetReferencers(Store, OldClass), TArray<FEntityMetaDataId>{ A });
				TestEqual(TEXT("The soft path and the skipped member are not references"), Store.NumReferencedObjects(), NumReferences + 1);

				// Neither a soft path nor a member its serialization skips is replaced
				TMap<UObject*, UObject*> ReplacementMap;
				ReplacementMap.Add(Old[14].Get(), New[14].Get());
				ReplacementMap.Add(Old[15].Get(), New[15].Get());
				FEntityMetaDataChanges Changes;
				Store.ReplaceObjectReferences(ReplacementMap, &Changes);
				TestTrue(TEXT("Nothing is updated for the soft path and the skipped member"), Changes.IsEmpty());

				for (int32 Index = 0; Index < NumReferences; ++Index)
				{
					ReplacementMap.Add(Old[Index].Get(), New[Index].Get());
				}
				ReplacementMap.Add(OldClass, NewClass);
				Store.ReplaceObjectReferences(ReplacementMap, &Changes);
				TestEqual(TEXT("A is updated"), Changes.Updated, TArray<FEntityMetaDataId>{ A });

				const FEntityMetaDataTestReferences* Replaced = Store.FindMetadata<FEntityMetaDataTestReferences>(A);
				TestTrue(TEXT("Hard"), Replaced->Hard.Get() == New[0].Get());
				TestTrue(TEXT("Weak"), Replaced->Weak.Get() == New[1].Get());
				TestTrue(TEXT("Interface"), Replaced->Interface.GetObject() == New[2].Get());
				TestTrue(TEXT("Class"), Replaced->Class.Get() == NewClass);
				TestTrue(TEXT("Static array"), Replaced->StaticArray[0].Get() == New[3].Get() && Replaced->StaticArray[1].Get() == New[4].Get());
				TestTrue(TEXT("Array"), Replaced->Array.Num() == 2 && Replaced->Array[0].Get() == New[5].Get() && Replaced->Array[1].Get() == New[6].Get());
				// Read by iteration: the replacement writes set elements and map keys in place, without rehashing the container
				TestTrue(TEXT("Set"), Replaced->Set.Num() == 1 && Replaced->Set.CreateConstIterator()->Get() == New[7].Get());
				TestTrue(TEXT("Map key and value"), Replaced->Map.Num() == 1 && Replaced->Map.CreateConstIterator()->Key.Get() == New[8].Get() && Replaced->Map.CreateConstIterator()->Value.Get() == New[9].Get());
				TestTrue(TEXT("Optional"), Replaced->Optional.IsSet() && Replaced->Optional.GetValue().Get() == New[10].Get());
				TestTrue(TEXT("Nested struct"), Replaced->Nested.Hard.Get() == New[11].Get() && Replaced->Nested.Weak.Get() == New[12].Get());
				TestTrue(TEXT("Array of structs"), Replaced->NestedArray.Num() == 1 && Replaced->NestedArray[0].Hard.Get() == New[13].Get());
				TestEqual(TEXT("The soft path is untouched"), Replaced->SoftPath, FSoftObjectPath(Old[14].Get()));
				TestTrue(TEXT("The skipped member is untouched"), Replaced->Skipped.Get() == Old[15].Get());

				for (int32 Index = 0; Index < NumReferences; ++Index)
				{
					TestEqual(*FString::Printf(TEXT("A references replacement %d"), Index), GetReferencers(Store, New[Index].Get()), TArray<FEntityMetaDataId>{ A });
				}
				TestEqual(TEXT("A references the new class"), GetReferencers(Store, NewClass), TArray<FEntityMetaDataId>{ A });
				TestEqual(TEXT("The replaced objects are no longer referenced"), Store.NumReferencedObjects(), NumReferences + 1);

				Store.RemovePackage(FName(WorldPackage));
				TestEqual(TEXT("Removed package: nothing is referenced"), Store.NumReferencedObjects(), 0);
			});

			// Soft pointers are followed whenever they resolve, including to an object that did not exist when the metadata was set
			// A replacement the property cannot hold is not stored
			It("ClearsReplacementsThePropertyCannotHold", [this]()
			{
				AddExpectedError(TEXT("Reference will be nulled"), EAutomationExpectedErrorFlags::Contains, 1);
				const TArray<TStrongObjectPtr<UObject>> NotAClass = MakeTestObjects(1);
				UClass* OldClass = UEntityMetaDataTestObject::StaticClass();
				FEntityMetaDataTestReferences References;
				References.Class = OldClass;

				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddMetadata(AddEntity(World, APath), References);
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));

				TMap<UObject*, UObject*> ReplacementMap;
				ReplacementMap.Add(OldClass, NotAClass[0].Get());
				FEntityMetaDataChanges Changes;
				Store.ReplaceObjectReferences(ReplacementMap, &Changes);
				TestEqual(TEXT("A is updated"), Changes.Updated, TArray<FEntityMetaDataId>{ A });
				TestNull(TEXT("The class reference is cleared"), Store.FindMetadata<FEntityMetaDataTestReferences>(A)->Class.Get());
				TestEqual(TEXT("Nothing is indexed"), Store.NumReferencedObjects(), 0);
			});

			It("ReplacesSoftReferencesThatResolveLater", [this]()
			{
				const TArray<TStrongObjectPtr<UObject>> Old = MakeTestObjects(2);
				const TArray<TStrongObjectPtr<UObject>> New = MakeTestObjects(2);
				UClass* OldClass = UEntityMetaDataTestObject::StaticClass();
				UClass* NewClass = UPackage::StaticClass();
				// A package of its own, so the object cannot be left over from an earlier run
				const FName LatePackageName = MakeUniqueObjectName(nullptr, UPackage::StaticClass(), TEXT("/Temp/EntityMetaDataLateBound"));
				const FSoftObjectPath LatePath(FTopLevelAssetPath(LatePackageName, TEXT("Late")));
				TestNull(TEXT("The late object is not in memory yet"), LatePath.ResolveObject());

				FEntityMetaDataTestSoftReferences Resolved;
				Resolved.Soft = Old[0].Get();
				Resolved.SoftClass = OldClass;
				Resolved.Hard = Old[1].Get();
				FEntityMetaDataTestSoftReferences Unresolved;
				Unresolved.Soft = LatePath;

				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddMetadata(AddEntity(World, APath), Resolved);
				AddMetadata(AddEntity(World, BPath), Unresolved);
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));
				const FEntityMetaDataId B = Store.FindEntity(FSoftObjectPath(BPath));
				TestEqual(TEXT("The hard reference is indexed"), GetReferencers(Store, Old[1].Get()), TArray<FEntityMetaDataId>{ A });
				TestEqual(TEXT("The soft references are not"), Store.NumReferencedObjects(), 1);

				TMap<UObject*, UObject*> ReplacementMap;
				ReplacementMap.Add(Old[0].Get(), New[0].Get());
				ReplacementMap.Add(Old[1].Get(), New[1].Get());
				ReplacementMap.Add(OldClass, NewClass);
				FEntityMetaDataChanges Changes;
				Store.ReplaceObjectReferences(ReplacementMap, &Changes);
				TestEqual(TEXT("Only A is updated"), Changes.Updated, TArray<FEntityMetaDataId>{ A });
				const FEntityMetaDataTestSoftReferences* ReplacedA = Store.FindMetadata<FEntityMetaDataTestSoftReferences>(A);
				TestEqual(TEXT("Soft object"), ReplacedA->Soft.ToSoftObjectPath(), FSoftObjectPath(New[0].Get()));
				TestEqual(TEXT("Soft class"), ReplacedA->SoftClass.ToSoftObjectPath(), FSoftObjectPath(NewClass));
				TestTrue(TEXT("Hard"), ReplacedA->Hard.Get() == New[1].Get());
				TestEqual(TEXT("The index follows the hard reference"), GetReferencers(Store, New[1].Get()), TArray<FEntityMetaDataId>{ A });

				// The object B's soft pointer names comes into memory
				UPackage* LatePackage = CreatePackage(*LatePackageName.ToString());
				UObject* Late = NewObject<UEntityMetaDataTestObject>(LatePackage, TEXT("Late"));
				UObject* Other = NewObject<UEntityMetaDataTestObject>(LatePackage, TEXT("Other"));
				ReplacementMap.Reset();
				ReplacementMap.Add(Late, Other);
				Changes.Reset();
				Store.ReplaceObjectReferences(ReplacementMap, &Changes);
				TestEqual(TEXT("B is updated once its soft pointer resolves"), Changes.Updated, TArray<FEntityMetaDataId>{ B });
				TestEqual(TEXT("B's soft pointer is replaced"), Store.FindMetadata<FEntityMetaDataTestSoftReferences>(B)->Soft.ToSoftObjectPath(), FSoftObjectPath(Other));
			});

			// A weak reference to a collected object clears itself: nothing to release, and nothing left in the index
			It("DropsWeakReferencesToCollectedObjects", [this]()
			{
				UPackage* WeakOrigin = CreatePackage(TEXT("/Temp/EntityMetaDataReleasedWeakOrigin"));
				UPackage* HardOrigin = CreatePackage(TEXT("/Temp/EntityMetaDataReleasedHardOrigin"));
				const FSoftObjectPath HardOriginPath(HardOrigin);

				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddMetadata(AddEntity(World, APath), FAssetCompileData(WeakOrigin));
				AddMetadata(AddEntity(World, BPath), MakeTransformMetadata(FTransform::Identity, HardOrigin));
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));
				const FEntityMetaDataId B = Store.FindEntity(FSoftObjectPath(BPath));
				TestEqual(TEXT("A references the weak origin"), GetReferencers(Store, WeakOrigin), TArray<FEntityMetaDataId>{ A });
				TestEqual(TEXT("B references the hard origin"), GetReferencers(Store, HardOrigin), TArray<FEntityMetaDataId>{ B });

				const FDelegateHandle Handle = FCoreUObjectDelegates::PostReachabilityAnalysis.AddLambda([&Store]()
				{
					Store.ReleaseUnreachableReferences();
				});
				ON_SCOPE_EXIT
				{
					FCoreUObjectDelegates::PostReachabilityAnalysis.Remove(Handle);
				};
				WeakOrigin = nullptr;
				HardOrigin = nullptr;
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

				TestFalse(TEXT("The weak reference cleared itself"), Store.FindMetadata<FAssetCompileData>(A)->Asset.IsValid());
				TArray<FSoftObjectPath> Unresolved;
				Store.GetUnresolvedObjectPaths(A, FAssetCompileData::StaticStruct(), Unresolved);
				TestTrue(TEXT("A weak reference leaves no unresolved path"), Unresolved.IsEmpty());
				Store.GetUnresolvedObjectPaths(B, FEntityMetaDataStoreTestValue::StaticStruct(), Unresolved);
				TestEqual(TEXT("The hard reference leaves its path"), Unresolved, TArray<FSoftObjectPath>{ HardOriginPath });
				TestEqual(TEXT("Nothing is referenced"), Store.NumReferencedObjects(), 0);

				// Removing the records finds nothing left to remove from the index
				Store.RemovePackage(FName(WorldPackage));
				TestEqual(TEXT("Removed package: nothing is referenced"), Store.NumReferencedObjects(), 0);
			});

			// Two unloaded objects both read as null: only the unresolved path tells them apart
			It("UpdatesWhenAnUnresolvedReferenceNamesAnotherObject", [this]()
			{
				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				FPackageEntity& AEntity = AddEntity(World, APath);
				AddMetadata(AEntity, MakeTransformMetadata(FTransform::Identity));
				AEntity.Metadata[0].UnresolvedObjectPaths.Emplace(TEXT("/Temp/OriginA.OriginA"));
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));

				FEntityMetaDataChanges Unchanged;
				Store.ApplyPackage(World, &Unchanged);
				TestTrue(TEXT("The same unresolved reference changes nothing"), Unchanged.IsEmpty());

				World.Entities[1].Metadata[0].UnresolvedObjectPaths[0] = FSoftObjectPath(TEXT("/Temp/OriginB.OriginB"));
				FEntityMetaDataChanges Changes;
				Store.ApplyPackage(World, &Changes);
				TestEqual(TEXT("A is updated"), Changes.Updated, TArray<FEntityMetaDataId>{ A });

				TArray<FSoftObjectPath> Unresolved;
				Store.GetUnresolvedObjectPaths(A, FEntityMetaDataStoreTestValue::StaticStruct(), Unresolved);
				TestEqual(TEXT("A has the new unresolved path"), Unresolved, TArray<FSoftObjectPath>{ FSoftObjectPath(TEXT("/Temp/OriginB.OriginB")) });
			});

			// The store mirrors the packages on disk: an object it references is collected like any other, its path kept
			It("ReleasesReferencesToCollectedObjects", [this]()
			{
				UPackage* Origin = CreatePackage(TEXT("/Temp/EntityMetaDataReleasedOrigin"));
				const FSoftObjectPath OriginPath(Origin);
				const TWeakObjectPtr<UPackage> WeakOrigin(Origin);

				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddMetadata(AddEntity(World, APath), MakeTransformMetadata(FTransform::Identity, Origin));
				AddMetadata(AddEntity(World, BPath), MakeTransformMetadata(FTransform::Identity, GetTransientPackage()));
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));
				const FEntityMetaDataId B = Store.FindEntity(FSoftObjectPath(BPath));
				TestEqual(TEXT("A references the origin"), GetReferencers(Store, Origin), TArray<FEntityMetaDataId>{ A });

				const FDelegateHandle Handle = FCoreUObjectDelegates::PostReachabilityAnalysis.AddLambda([&Store]()
				{
					Store.ReleaseUnreachableReferences();
				});
				ON_SCOPE_EXIT
				{
					FCoreUObjectDelegates::PostReachabilityAnalysis.Remove(Handle);
				};
				Origin = nullptr;
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

				TestFalse(TEXT("The store did not keep the origin alive"), WeakOrigin.IsValid());
				TestNull(TEXT("A's origin is cleared"), Store.FindMetadata<FEntityMetaDataStoreTestValue>(A)->Origin.Get());
				TArray<FSoftObjectPath> Unresolved;
				Store.GetUnresolvedObjectPaths(A, FEntityMetaDataStoreTestValue::StaticStruct(), Unresolved);
				TestEqual(TEXT("A keeps the origin's path"), Unresolved, TArray<FSoftObjectPath>{ OriginPath });
				TestTrue(TEXT("B keeps its reachable origin"), Store.FindMetadata<FEntityMetaDataStoreTestValue>(B)->Origin.Get() == GetTransientPackage());
				TestEqual(TEXT("Only the reachable origin is still indexed"), Store.NumReferencedObjects(), 1);
				TestEqual(TEXT("B references it"), GetReferencers(Store, GetTransientPackage()), TArray<FEntityMetaDataId>{ B });

				// A's slot is reused: the released reference left nothing behind
				World.Entities.RemoveAt(1);
				Store.ApplyPackage(World);
				AddMetadata(AddEntity(World, NPath), MakeTransformMetadata(FTransform::Identity, GetTransientPackage()));
				Store.ApplyPackage(World);
				const FEntityMetaDataId N = Store.FindEntity(FSoftObjectPath(NPath));
				TestEqual(TEXT("N reuses A's slot"), N.Index, A.Index);
				TestEqual(TEXT("Two records reference the reachable origin"), GetReferencers(Store, GetTransientPackage()).Num(), 2);
				TestTrue(TEXT("B references the reachable origin"), GetReferencers(Store, GetTransientPackage()).Contains(B));
				TestTrue(TEXT("N references the reachable origin"), GetReferencers(Store, GetTransientPackage()).Contains(N));
				Unresolved.Reset();
				Store.GetUnresolvedObjectPaths(N, FEntityMetaDataStoreTestValue::StaticStruct(), Unresolved);
				TestTrue(TEXT("N has no unresolved path"), Unresolved.IsEmpty());
				Store.RemovePackage(FName(WorldPackage));
				TestEqual(TEXT("Removed package: nothing is referenced"), Store.NumReferencedObjects(), 0);
			});

			// A non-nullable property refuses null through its checked setter: its reference is cleared all the same
			It("ClearsNonNullableReferences", [this]()
			{
				FProperty* HardProperty = FEntityMetaDataTestInner::StaticStruct()->FindPropertyByName(TEXT("Hard"));
				HardProperty->SetPropertyFlags(CPF_NonNullable);
				ON_SCOPE_EXIT
				{
					HardProperty->ClearPropertyFlags(CPF_NonNullable);
				};

				UPackage* Released = CreatePackage(TEXT("/Temp/EntityMetaDataNonNullableReleased"));
				const FSoftObjectPath ReleasedPath(Released);
				const TWeakObjectPtr<UPackage> WeakReleased(Released);
				const TArray<TStrongObjectPtr<UObject>> Replaced = MakeTestObjects(1);
				FEntityMetaDataTestInner ReferencesReleased;
				ReferencesReleased.Hard = Released;
				FEntityMetaDataTestInner ReferencesReplaced;
				ReferencesReplaced.Hard = Replaced[0].Get();

				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				AddMetadata(AddEntity(World, APath), ReferencesReleased);
				AddMetadata(AddEntity(World, BPath), ReferencesReplaced);
				FEntityMetaDataStore Store;
				Store.ApplyPackage(World);
				const FEntityMetaDataId A = Store.FindEntity(FSoftObjectPath(APath));
				const FEntityMetaDataId B = Store.FindEntity(FSoftObjectPath(BPath));

				TMap<UObject*, UObject*> ReplacementMap;
				ReplacementMap.Add(Replaced[0].Get(), nullptr);
				FEntityMetaDataChanges Changes;
				Store.ReplaceObjectReferences(ReplacementMap, &Changes);
				TestEqual(TEXT("Only B is updated"), Changes.Updated, TArray<FEntityMetaDataId>{ B });
				TestNull(TEXT("B's reference is replaced by nothing"), Store.FindMetadata<FEntityMetaDataTestInner>(B)->Hard.Get());
				TestEqual(TEXT("Only A's reference is still indexed"), Store.NumReferencedObjects(), 1);

				const FDelegateHandle Handle = FCoreUObjectDelegates::PostReachabilityAnalysis.AddLambda([&Store]()
				{
					Store.ReleaseUnreachableReferences();
				});
				ON_SCOPE_EXIT
				{
					FCoreUObjectDelegates::PostReachabilityAnalysis.Remove(Handle);
				};
				Released = nullptr;
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

				TestFalse(TEXT("The store did not keep the object alive"), WeakReleased.IsValid());
				TestNull(TEXT("A's reference is cleared"), Store.FindMetadata<FEntityMetaDataTestInner>(A)->Hard.Get());
				TArray<FSoftObjectPath> Unresolved;
				Store.GetUnresolvedObjectPaths(A, FEntityMetaDataTestInner::StaticStruct(), Unresolved);
				TestEqual(TEXT("A keeps the object's path"), Unresolved, TArray<FSoftObjectPath>{ ReleasedPath });
				TestEqual(TEXT("Nothing is indexed"), Store.NumReferencedObjects(), 0);
			});
		});

		Describe("CompareStores", [this]()
		{
			// Two sides of the same world: what the headers say and what loading produced
			auto MakeWorld = [](const FTransform& ATransform, bool bRecomputeNormals)
			{
				FPackageContents World = MakeContents(WorldPackage);
				AddEntity(World, LevelPath);
				FPackageEntity& A = AddEntity(World, APath);
				A.ClassPath = FTopLevelAssetPath(TEXT("/Temp/Prefab"), TEXT("Prefab_C"));
				AddMetadata(A, MakeTransformMetadata(ATransform));
				FMeshBuildSettings BuildSettings;
				BuildSettings.bRecomputeNormals = bRecomputeNormals;
				AddMetadata(A, BuildSettings);
				AddEntity(World, BPath);
				return World;
			};

			It("MatchesIdenticalStores", [this, MakeWorld]()
			{
				FEntityMetaDataStore Read;
				FEntityMetaDataStore Loaded;
				Read.ApplyPackage(MakeWorld(MakeTranslation(1.0), true));
				Loaded.ApplyPackage(MakeWorld(MakeTranslation(1.0), true));

				TArray<FEntityMetaDataDiff> Diffs;
				CompareStores(Read, Loaded, FCompareOptions(), Diffs);
				TestEqual(TEXT("No differences"), Diffs.Num(), 0);
			});

			It("ToleratesRoundingAndEquivalentRotations", [this, MakeWorld]()
			{
				const FQuat Rotation(FVector::UpVector, 0.5);
				FEntityMetaDataStore Read;
				FEntityMetaDataStore Loaded;
				Read.ApplyPackage(MakeWorld(FTransform(Rotation, FVector(1.0, 0.0, 0.0)), true));
				Loaded.ApplyPackage(MakeWorld(FTransform(-Rotation, FVector(1.0 + 1e-7, 0.0, 0.0)), true));

				TArray<FEntityMetaDataDiff> Diffs;
				CompareStores(Read, Loaded, FCompareOptions(), Diffs);
				TestEqual(TEXT("q and -q, and a rounding error, are the same transform"), Diffs.Num(), 0);
			});

			It("ReportsEveryKindOfDifference", [this, MakeWorld]()
			{
				FPackageContents ReadWorld = MakeWorld(MakeTranslation(1.0), true);
				AddEntity(ReadWorld, XPath);
				FPackageContents LoadedWorld = MakeWorld(MakeTranslation(2.0), false);
				AddEntity(LoadedWorld, NPath);
				LoadedWorld.Entities[1].ClassPath = FTopLevelAssetPath(TEXT("/Temp/OtherPrefab"), TEXT("OtherPrefab_C"));
				AddMetadata(LoadedWorld.Entities[2], MakeTransformMetadata(MakeTranslation(3.0)));

				FEntityMetaDataStore Read;
				FEntityMetaDataStore Loaded;
				Read.ApplyPackage(ReadWorld);
				Loaded.ApplyPackage(LoadedWorld);

				TArray<FEntityMetaDataDiff> Diffs;
				CompareStores(Read, Loaded, FCompareOptions(), Diffs);

				auto FindDiff = [&Diffs](EEntityMetaDataDiffKind Kind, const TCHAR* Path, const TCHAR* DetailPart) -> const FEntityMetaDataDiff*
				{
					return Diffs.FindByPredicate([Kind, Path, DetailPart](const FEntityMetaDataDiff& Diff)
					{
						return Diff.Kind == Kind && Diff.EntityPath == FSoftObjectPath(Path) && Diff.Detail.Contains(DetailPart);
					});
				};
				TestNotNull(TEXT("Entity on the read side only"), FindDiff(EEntityMetaDataDiffKind::OnlyRead, XPath, TEXT("")));
				TestNotNull(TEXT("Entity on the loaded side only"), FindDiff(EEntityMetaDataDiffKind::OnlyLoaded, NPath, TEXT("")));
				TestNotNull(TEXT("Class"), FindDiff(EEntityMetaDataDiffKind::Class, APath, TEXT("OtherPrefab_C")));
				TestNotNull(TEXT("Transform field"),
					FindDiff(EEntityMetaDataDiffKind::StructValue, APath, TEXT("/Script/EntityMetaData.EntityMetaDataStoreTestValue.LocalTransform")));
				TestNotNull(TEXT("Bitfield"),
					FindDiff(EEntityMetaDataDiffKind::StructValue, APath, TEXT("MeshBuildSettings.bRecomputeNormals")));
				TestNotNull(TEXT("Metadata on one side only"),
					FindDiff(EEntityMetaDataDiffKind::StructCount, BPath, TEXT("/Script/EntityMetaData.EntityMetaDataStoreTestValue: read 0, loaded 1")));
				TestEqual(TEXT("Nothing else"), Diffs.Num(), 6);

				for (int32 Index = 1; Index < Diffs.Num(); ++Index)
				{
					TestTrue(TEXT("Sorted by entity path"), Diffs[Index - 1].EntityPath.ToString() <= Diffs[Index].EntityPath.ToString());
				}
			});
		});

	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
