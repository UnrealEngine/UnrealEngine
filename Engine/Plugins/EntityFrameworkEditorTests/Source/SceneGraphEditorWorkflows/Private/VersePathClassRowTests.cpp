// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Templates/SubclassOf.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "ObjectTools.h"
#include "SceneGraphUtil.h"
#include "EntityPrefab.h"
#include "IVerseAccessSpecifierProvider.h"
#include "TransformEntityComponent.h"
#include "Elements/Columns/TedsVersePathRegistryColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"

#define LOCTEXT_NAMESPACE "VersePathClassRowTests"

namespace FVersePathClassRowTests
{
	using namespace UE::Editor::DataStorage;

	static void MakeGloballyUniqueTestAssetPathName(const FString& Path, FString& PackageName, FString& Name)
	{
		// Hex digits only: the Short format's base64 alphabet can emit '-', which FVersePath::TryMake
		// rejects, and the class's Verse path is derived from this name.
		Name = Name + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		PackageName = Path / Name;
	}

	BEGIN_DEFINE_SPEC(FVersePathClassRowTestFixture, "SceneGraph.VersePathClassRow",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

		TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext = nullptr;
		UWorld*          World = nullptr;
		TArray<UObject*> Assets;
		ICoreProvider*   Storage = nullptr;
		bool             bRegisteredTestMountPoint = false;

		/** Content directory for the /SceneGraphTests/ mount; nothing is ever written there. */
		static FString TestMountContentDir()
		{
			return FPaths::ProjectIntermediateDir() / TEXT("SceneGraphTestsAutomation/");
		}

		/** Creates a prefab under a Verse-path-bearing plugin mount and tracks it for cleanup. */
		UEntityPrefab* CreateTestPrefabOfType(TSubclassOf<verse::entity> BaseType, FString Name)
		{
			FString PackageName;
			MakeGloballyUniqueTestAssetPathName(TEXT("/SceneGraphTests"), PackageName, Name);

			// Plain AddError instead of the ENTITY_TEST_* macros: those expand to a bare `return;`
			// on failure, which does not compile in a pointer-returning helper.
			UEntityPrefab* Prefab = UE::SceneGraphUtil::CreatePrefabOfType(BaseType, Name, PackageName);
			if (!Prefab)
			{
				AddError(TEXT("Expecting prefab to be valid."));
				return nullptr;
			}
			Assets.Add(Prefab);

			if (!Prefab->GeneratedClass)
			{
				AddError(TEXT("Expecting prefab to have a generated class."));
				return nullptr;
			}
			// Guard the mount assumption: without a plugin VersePath every assertion below is vacuous.
			if (!Prefab->GeneratedClass->GetVersePath().IsValid())
			{
				AddError(TEXT("Expecting the test mount to yield a valid Verse path."));
				return nullptr;
			}
			return Prefab;
		}

		UEntityPrefab* CreateTestPrefab(FString Name)
		{
			return CreateTestPrefabOfType(verse::entity::StaticClass(), MoveTemp(Name));
		}

		FString NormalizedPathFor(const UEntityPrefab& Prefab) const
		{
			return NormalizeVersePathForLookup(Prefab.GeneratedClass->GetVersePath().ToString());
		}

		/** Adds a transform_component to the prefab's CDO the way the Content Browser factory does. */
		bool AddTransformComponentToCDO(UEntityPrefab& Prefab)
		{
			verse::entity* CDOEntity = GetMutableDefault<verse::entity>(Prefab.GeneratedClass);
			if (!CDOEntity)
			{
				AddError(TEXT("Expecting the generated class to have a CDO entity."));
				return false;
			}
			if (!UE::SceneGraphAPI::GetOrCreateComponentByType<verse::transform_component>(CDOEntity))
			{
				AddError(TEXT("Expecting a transform component to be added to the CDO."));
				return false;
			}
			return true;
		}

		/** The key member seeding interns for the CDO's transform component: class path + '/' + member name. */
		FString TransformMemberKeyFor(const UEntityPrefab& Prefab) const
		{
			return NormalizeVersePathForLookup(
				NormalizedPathFor(Prefab) + TEXT("/") + verse::transform_component::StaticClass()->GetName());
		}

		RowHandle LookupRow(const FString& NormalizedPath) const
		{
			return Storage->LookupMappedRow(VersePathMappingDomain, FMapKeyView(FStringView(NormalizedPath)));
		}

	END_DEFINE_SPEC(FVersePathClassRowTestFixture)

	void FVersePathClassRowTestFixture::Define()
	{
		BeforeEach([this]()
		{
			// Headless runs load the SceneGraphTests module without mounting its content, and the
			// asset registry's rename broadcast fatally asserts on a package root it cannot map.
			if (!FPackageName::MountPointExists(TEXT("/SceneGraphTests/")))
			{
				FPackageName::RegisterMountPoint(TEXT("/SceneGraphTests/"), TestMountContentDir());
				bRegisteredTestMountPoint = true;
			}

			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor);
			World = TestContext->TestWorld;
			Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting TEDS to be available."), Storage);
		});

		AfterEach([this]()
		{
			TestContext.Reset();
			ObjectTools::ForceDeleteObjects(Assets, false);
			Assets.Empty();

			if (bRegisteredTestMountPoint)
			{
				FPackageName::UnRegisterMountPoint(TEXT("/SceneGraphTests/"), TestMountContentDir());
				bRegisteredTestMountPoint = false;
			}
		});

		It("CreatesClassRowWithExplicitAccessColumns", [this]()
		{
			UEntityPrefab* Prefab = CreateTestPrefab(TEXT("CreateRow"));
			if (!Prefab)
			{
				return;
			}

			const RowHandle Row = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get());
			ENTITY_TEST_TRUE(TEXT("Expecting the created row to be available."), Storage->IsRowAvailable(Row));
			ENTITY_TEST_TRUE(TEXT("Expecting a class row."), Storage->HasColumns<FVersePathKindClassTag>(Row));

			const FVersePathReadAccessColumn* Read = Storage->GetColumn<FVersePathReadAccessColumn>(Row);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting a read access column."), Read);
			const FVersePathConstructorAccessColumn* Ctor = Storage->GetColumn<FVersePathConstructorAccessColumn>(Row);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting a constructor access column."), Ctor);
			if (!Read || !Ctor)
			{
				return;
			}
			ENTITY_TEST_EQUAL(TEXT("Expecting read access set Public."), Read->ReadAccess, EVerseAccessLevel::Public);
			ENTITY_TEST_EQUAL(TEXT("Expecting constructor access set Internal."), Ctor->ConstructorAccess, EVerseAccessLevel::Internal);

			// The row is mapped in the mapping domain, not just floating.
			ENTITY_TEST_EQUAL(TEXT("Expecting the row to resolve by its Verse path."), LookupRow(NormalizedPathFor(*Prefab)), Row);

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Prefab));
		});

		It("MarksRowAuthoredWhenParamsSayAuthored", [this]()
		{
			UEntityPrefab* Prefab = CreateTestPrefab(TEXT("AuthoredParams"));
			if (!Prefab)
			{
				return;
			}

			FVersePathClassRowParams Params;
			Params.ReadAccess        = EVerseAccessLevel::Internal;
			Params.ConstructorAccess = EVerseAccessLevel::Internal;
			Params.bAuthored         = true;

			const RowHandle Row = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get(), Params);
			const FVersePathReadAccessColumn* Read = Storage->GetColumn<FVersePathReadAccessColumn>(Row);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting a read access column."), Read);
			if (!Read)
			{
				return;
			}
			ENTITY_TEST_EQUAL(TEXT("Expecting the caller's level, not the default."),
				Read->ReadAccess, EVerseAccessLevel::Internal);
			ENTITY_TEST_TRUE(TEXT("Expecting the row to be marked authored."),
				Storage->HasColumns<FVersePathAccessAuthoredTag>(Row));

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Prefab));
		});

		It("DoesNotMarkRowAuthoredForDefaultParams", [this]()
		{
			UEntityPrefab* Prefab = CreateTestPrefab(TEXT("DefaultParams"));
			if (!Prefab)
			{
				return;
			}

			const RowHandle Row = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get());
			ENTITY_TEST_FALSE(TEXT("Expecting a defaulted row NOT to be marked authored."),
				Storage->HasColumns<FVersePathAccessAuthoredTag>(Row));

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Prefab));
		});

		It("CreatesReadGrantRelationsForScopedAuthoredPolicy", [this]()
		{
			// The grantee must be a real row, so create a second prefab and grant to its path.
			UEntityPrefab* Grantee = CreateTestPrefab(TEXT("GranteeModule"));
			UEntityPrefab* Prefab  = CreateTestPrefab(TEXT("ScopedParams"));
			if (!Grantee || !Prefab)
			{
				return;
			}
			const RowHandle GranteeRow = CreateVersePathClassRow(*Storage, *Grantee->GeneratedClass.Get());
			const FString GranteePath  = NormalizedPathFor(*Grantee);

			FVersePathClassRowParams Params;
			Params.ReadAccess = EVerseAccessLevel::Scoped;
			Params.bAuthored  = true;
			Params.ReadGrantPaths.Add(GranteePath);

			const RowHandle Row = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get(), Params);

			const RelationTypeHandle GrantRel = Storage->FindRelationType(VersePathGrantsReadAccessRelationName);
			ENTITY_TEST_TRUE(TEXT("Expecting the read-grant relation type to exist."),
				GrantRel != InvalidRelationTypeHandle);
			ENTITY_TEST_TRUE(TEXT("Expecting a read grant edge to the grantee row."),
				Storage->HasRelation(GrantRel, Row, GranteeRow));

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Prefab));
			RemoveVersePathClassRow(*Storage, GranteePath);
		});

		It("CreateRetainsAllSiblingSubclassRelations", [this]()
		{
			UEntityPrefab* Parent = CreateTestPrefab(TEXT("SubclassParent"));
			if (!Parent)
			{
				return;
			}

			TSubclassOf<verse::entity> ParentClass(Parent->GeneratedClass.Get());
			UEntityPrefab* ChildA = CreateTestPrefabOfType(ParentClass, TEXT("SubclassChildA"));
			UEntityPrefab* ChildB = CreateTestPrefabOfType(ParentClass, TEXT("SubclassChildB"));
			if (!ChildA || !ChildB)
			{
				return;
			}

			const RowHandle ParentRow = CreateVersePathClassRow(*Storage, *ParentClass.Get());
			const RowHandle ChildARow = CreateVersePathClassRow(*Storage, *ChildA->GeneratedClass.Get());
			const RowHandle ChildBRow = CreateVersePathClassRow(*Storage, *ChildB->GeneratedClass.Get());
			const RelationTypeHandle SubClassRelation = Storage->FindRelationType(VersePathSubClassRelationName);

			ENTITY_TEST_TRUE(TEXT("Expecting the first child to remain related to the shared parent."),
				Storage->HasRelation(SubClassRelation, ChildARow, ParentRow));
			ENTITY_TEST_TRUE(TEXT("Expecting the second child to be related to the shared parent."),
				Storage->HasRelation(SubClassRelation, ChildBRow, ParentRow));

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*ChildA));
			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*ChildB));
			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Parent));
		});

		It("RenameMovesTheRow", [this]()
		{
			UEntityPrefab* Prefab = CreateTestPrefab(TEXT("RenameMe"));
			if (!Prefab)
			{
				return;
			}
			const RowHandle OriginalRow = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get());
			const FString OldPath = NormalizedPathFor(*Prefab);

			// Rename the asset in place; the generated class picks up the new package/name synchronously.
			FString NewName = TEXT("RenamedTo");
			FString NewPackageName;
			MakeGloballyUniqueTestAssetPathName(TEXT("/SceneGraphTests"), NewPackageName, NewName);
			UPackage* NewPackage = CreatePackage(*NewPackageName);
			const bool bRenamed = Prefab->Rename(*NewName, NewPackage, REN_DontCreateRedirectors);
			ENTITY_TEST_TRUE(TEXT("Expecting the asset rename to succeed."), bRenamed);
			if (!bRenamed)
			{
				return;
			}
			const FString NewPath = NormalizedPathFor(*Prefab);
			ENTITY_TEST_TRUE(TEXT("Expecting the rename to change the Verse path."), NewPath != OldPath);

			const RowHandle NewRow = RenameVersePathClassRow(*Storage, OldPath, *Prefab->GeneratedClass.Get());
			ENTITY_TEST_EQUAL(TEXT("Expecting the same row to be reused."), NewRow, OriginalRow);
			ENTITY_TEST_EQUAL(TEXT("Expecting the new path to resolve to it."), LookupRow(NewPath), OriginalRow);
			ENTITY_TEST_EQUAL(TEXT("Expecting the old path to no longer resolve."), LookupRow(OldPath), InvalidRowHandle);

			RemoveVersePathClassRow(*Storage, NewPath);
		});

		It("RenameIntoOccupiedDestinationLeavesSourceMapped", [this]()
		{
			UEntityPrefab* A = CreateTestPrefab(TEXT("OccupiedA"));
			UEntityPrefab* B = CreateTestPrefab(TEXT("OccupiedB"));
			if (!A || !B)
			{
				return;
			}
			const RowHandle ARow = CreateVersePathClassRow(*Storage, *A->GeneratedClass.Get());
			CreateVersePathClassRow(*Storage, *B->GeneratedClass.Get());
			const FString APath = NormalizedPathFor(*A);

			// Ask to move A onto B's still-occupied path by passing B's class as the destination.
			const RowHandle Result = RenameVersePathClassRow(*Storage, APath, *B->GeneratedClass.Get());
			ENTITY_TEST_EQUAL(TEXT("Expecting the rename to be refused."), Result, InvalidRowHandle);
			ENTITY_TEST_EQUAL(TEXT("Expecting A to remain mapped at its original path."), LookupRow(APath), ARow);

			RemoveVersePathClassRow(*Storage, APath);
			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*B));
		});

		It("CreateSetsParamsOnExistingRow", [this]()
		{
			UEntityPrefab* Prefab = CreateTestPrefab(TEXT("SetAgain"));
			if (!Prefab)
			{
				return;
			}

			const RowHandle Row = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get());
			ENTITY_TEST_FALSE(TEXT("Expecting the first create NOT to mark the row authored."),
				Storage->HasColumns<FVersePathAccessAuthoredTag>(Row));

			FVersePathClassRowParams Params;
			Params.ReadAccess        = EVerseAccessLevel::Internal;
			Params.ConstructorAccess = EVerseAccessLevel::Internal;
			Params.bAuthored         = true;

			// A class row that was never compile-adopted has Params set in place rather than being returned untouched.
			const RowHandle SecondRow = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get(), Params);
			ENTITY_TEST_EQUAL(TEXT("Expecting the same row to be reused."), SecondRow, Row);

			const FVersePathReadAccessColumn* Read = Storage->GetColumn<FVersePathReadAccessColumn>(Row);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting a read access column."), Read);
			if (!Read)
			{
				return;
			}
			ENTITY_TEST_EQUAL(TEXT("Expecting the second create to apply the caller's level."),
				Read->ReadAccess, EVerseAccessLevel::Internal);
			ENTITY_TEST_TRUE(TEXT("Expecting the second create to mark the row authored."),
				Storage->HasColumns<FVersePathAccessAuthoredTag>(Row));

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Prefab));
		});

		It("RemoveSkipsStubRows", [this]()
		{
			UEntityPrefab* Prefab = CreateTestPrefab(TEXT("StubGuard"));
			if (!Prefab)
			{
				return;
			}

			// Granting to a path with no row mints a stub there; Remove must refuse to tear it down.
			const FString StubPath = NormalizedPathFor(*Prefab) + TEXT("stubtarget");
			FVersePathClassRowParams Params;
			Params.ReadAccess = EVerseAccessLevel::Scoped;
			Params.bAuthored  = true;
			Params.ReadGrantPaths.Add(StubPath);
			CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get(), Params);

			const RowHandle StubRow = LookupRow(StubPath);
			ENTITY_TEST_TRUE(TEXT("Expecting the grant target stub to have been minted."),
				Storage->IsRowAvailable(StubRow));

			RemoveVersePathClassRow(*Storage, StubPath);
			ENTITY_TEST_TRUE(TEXT("Expecting the stub to survive, it is not a class row."),
				Storage->IsRowAvailable(StubRow));

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Prefab));
		});

		It("RemoveLeavesGrantTargetInPlace", [this]()
		{
			UEntityPrefab* Grantee = CreateTestPrefab(TEXT("GrantTarget"));
			UEntityPrefab* Granter = CreateTestPrefab(TEXT("Granter"));
			if (!Grantee || !Granter)
			{
				return;
			}
			const RowHandle GranteeRow = CreateVersePathClassRow(*Storage, *Grantee->GeneratedClass.Get());
			const FString GranteePath  = NormalizedPathFor(*Grantee);

			FVersePathClassRowParams Params;
			Params.ReadAccess = EVerseAccessLevel::Scoped;
			Params.bAuthored  = true;
			Params.ReadGrantPaths.Add(GranteePath);
			CreateVersePathClassRow(*Storage, *Granter->GeneratedClass.Get(), Params);

			// While the granter's edge targets the grantee, removal would rewrite the granter's
			// saved scope list on its next save, so it must be refused.
			RemoveVersePathClassRow(*Storage, GranteePath);
			ENTITY_TEST_TRUE(TEXT("Expecting the grant target row to survive removal."),
				Storage->IsRowAvailable(GranteeRow));

			// Removing the granter destroys its edges, which releases the grantee.
			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Granter));
			RemoveVersePathClassRow(*Storage, GranteePath);
			ENTITY_TEST_FALSE(TEXT("Expecting the grant target row to be removable once unreferenced."),
				Storage->IsRowAvailable(GranteeRow));
		});

		It("ForceDeletingThePrefabRemovesTheRow", [this]()
		{
			// The control prefab's row must survive: the delete has to be targeted, not a sweep.
			UEntityPrefab* Control = CreateTestPrefab(TEXT("DeleteControl"));
			UEntityPrefab* Prefab  = CreateTestPrefab(TEXT("DeleteViaRegistry"));
			if (!Control || !Prefab || !AddTransformComponentToCDO(*Prefab))
			{
				return;
			}
			CreateVersePathClassRow(*Storage, *Control->GeneratedClass.Get());
			CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get());
			const FString ControlPath = NormalizedPathFor(*Control);
			const FString Path = NormalizedPathFor(*Prefab);
			const FString MemberKey = TransformMemberKeyFor(*Prefab);
			ENTITY_TEST_TRUE(TEXT("Expecting the row to be mapped before the delete."),
				Storage->IsRowAvailable(LookupRow(Path)));

			// The delete notification alone must unmap the row; this isolates the module
			// handler's Verse path derivation from the rest of the force delete machinery.
			IAssetRegistry::GetChecked().AssetDeleted(Prefab);
			const RowHandle RowAfterBroadcast = LookupRow(Path);
			ENTITY_TEST_TRUE(TEXT("Expecting the delete broadcast to unmap the class row."),
				RowAfterBroadcast == InvalidRowHandle || !Storage->IsRowAvailable(RowAfterBroadcast));
			const RowHandle MemberRowAfterBroadcast = LookupRow(MemberKey);
			ENTITY_TEST_TRUE(TEXT("Expecting the delete broadcast to unmap the member row."),
				MemberRowAfterBroadcast == InvalidRowHandle || !Storage->IsRowAvailable(MemberRowAfterBroadcast));

			// Delete for real as well; drop it from Assets so AfterEach cannot double-delete.
			Assets.Remove(Prefab);
			ObjectTools::ForceDeleteObjects({Prefab}, false);

			const RowHandle Row = LookupRow(Path);
			ENTITY_TEST_TRUE(TEXT("Expecting no stale row after the force delete."),
				Row == InvalidRowHandle || !Storage->IsRowAvailable(Row));
			ENTITY_TEST_TRUE(TEXT("Expecting the control prefab's row to survive."),
				Storage->IsRowAvailable(LookupRow(ControlPath)));

			RemoveVersePathClassRow(*Storage, ControlPath);
		});

		It("RenamingThePrefabAssetMovesTheRow", [this]()
		{
			UEntityPrefab* Prefab = CreateTestPrefab(TEXT("RenameViaRegistry"));
			if (!Prefab)
			{
				return;
			}
			CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get());
			const FString OldPath = NormalizedPathFor(*Prefab);
			const FString OldObjectPath = Prefab->GetPathName();

			// Rename the way the content browser does, then fire the asset registry's rename
			// broadcast so the module handler derives the old Verse path from the old asset path.
			// IAssetTools::RenameAssets is unusable here: it refuses the unmounted test root.
			FString NewName = TEXT("RenamedViaRegistry");
			FString NewPackageName;
			MakeGloballyUniqueTestAssetPathName(TEXT("/SceneGraphTests"), NewPackageName, NewName);
			UPackage* NewPackage = CreatePackage(*NewPackageName);
			const bool bRenamed = Prefab->Rename(*NewName, NewPackage, REN_DontCreateRedirectors);
			ENTITY_TEST_TRUE(TEXT("Expecting the asset rename to succeed."), bRenamed);
			if (!bRenamed)
			{
				return;
			}
			IAssetRegistry::GetChecked().AssetRenamed(Prefab, OldObjectPath);

			const FString NewPath = NormalizedPathFor(*Prefab);
			ENTITY_TEST_TRUE(TEXT("Expecting the rename to change the Verse path."), NewPath != OldPath);
			ENTITY_TEST_TRUE(TEXT("Expecting the new path to map to an available class row."),
				Storage->IsRowAvailable(LookupRow(NewPath)));
			const RowHandle OldRow = LookupRow(OldPath);
			ENTITY_TEST_TRUE(TEXT("Expecting the old path to no longer map to an available row."),
				OldRow == InvalidRowHandle || !Storage->IsRowAvailable(OldRow));

			RemoveVersePathClassRow(*Storage, NewPath);
		});

		It("CreateSeedsMemberRowsFromThePrefabCDO", [this]()
		{
			UEntityPrefab* Prefab = CreateTestPrefab(TEXT("MemberSeed"));
			if (!Prefab || !AddTransformComponentToCDO(*Prefab))
			{
				return;
			}

			const RowHandle ClassRow = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get());
			const FString MemberKey = TransformMemberKeyFor(*Prefab);
			const RowHandle MemberRow = LookupRow(MemberKey);
			ENTITY_TEST_TRUE(TEXT("Expecting the member key to map to an available row."),
				Storage->IsRowAvailable(MemberRow));
			ENTITY_TEST_TRUE(TEXT("Expecting a Data kind field row."),
				Storage->HasColumns<FVersePathKindFieldTag>(MemberRow));

			const FVersePathReadAccessColumn* Read = Storage->GetColumn<FVersePathReadAccessColumn>(MemberRow);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting a read access column."), Read);
			const FVersePathRegistryHandleColumn* Handle = Storage->GetColumn<FVersePathRegistryHandleColumn>(MemberRow);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting a registry handle column."), Handle);
			if (!Read || !Handle)
			{
				return;
			}
			ENTITY_TEST_EQUAL(TEXT("Expecting the compile path's Internal default."),
				Read->ReadAccess, EVerseAccessLevel::Internal);
			ENTITY_TEST_TRUE(TEXT("Expecting a zero registry handle; the row is seeded, not mirror owned."),
				Handle->Index == 0 && Handle->Generation == 0);

			const RelationTypeHandle ChildOf = Storage->FindRelationType(VersePathChildOfRelationName);
			ENTITY_TEST_EQUAL(TEXT("Expecting the member row's parent to be the class row."),
				Storage->GetRelationObject(ChildOf, MemberRow), ClassRow);

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Prefab));
		});

		It("RenamingThePrefabAssetMovesMemberRows", [this]()
		{
			UEntityPrefab* Prefab = CreateTestPrefab(TEXT("RenameMembers"));
			if (!Prefab || !AddTransformComponentToCDO(*Prefab))
			{
				return;
			}
			CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get());
			const FString OldMemberKey = TransformMemberKeyFor(*Prefab);
			const RowHandle MemberRow = LookupRow(OldMemberKey);
			ENTITY_TEST_TRUE(TEXT("Expecting the member row to be mapped before the rename."),
				Storage->IsRowAvailable(MemberRow));
			const FString OldObjectPath = Prefab->GetPathName();

			// Rename the way the content browser does, then fire the asset registry's rename
			// broadcast so the module handler runs RenameVersePathClassRow with the old path.
			FString NewName = TEXT("RenamedMembersTo");
			FString NewPackageName;
			MakeGloballyUniqueTestAssetPathName(TEXT("/SceneGraphTests"), NewPackageName, NewName);
			UPackage* NewPackage = CreatePackage(*NewPackageName);
			const bool bRenamed = Prefab->Rename(*NewName, NewPackage, REN_DontCreateRedirectors);
			ENTITY_TEST_TRUE(TEXT("Expecting the asset rename to succeed."), bRenamed);
			if (!bRenamed)
			{
				return;
			}
			IAssetRegistry::GetChecked().AssetRenamed(Prefab, OldObjectPath);

			const FString NewMemberKey = TransformMemberKeyFor(*Prefab);
			ENTITY_TEST_TRUE(TEXT("Expecting the member key to change with the class path."),
				NewMemberKey != OldMemberKey);
			ENTITY_TEST_EQUAL(TEXT("Expecting the new member key to map to the same row."),
				LookupRow(NewMemberKey), MemberRow);
			const RowHandle OldKeyRow = LookupRow(OldMemberKey);
			ENTITY_TEST_TRUE(TEXT("Expecting the old member key to no longer map to an available row."),
				OldKeyRow == InvalidRowHandle || !Storage->IsRowAvailable(OldKeyRow));

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Prefab));
		});

		It("RemoveUnmapsMemberRows", [this]()
		{
			UEntityPrefab* Prefab = CreateTestPrefab(TEXT("RemoveMembers"));
			if (!Prefab || !AddTransformComponentToCDO(*Prefab))
			{
				return;
			}
			const RowHandle ClassRow = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get());
			const FString MemberKey = TransformMemberKeyFor(*Prefab);
			const RowHandle MemberRow = LookupRow(MemberKey);
			ENTITY_TEST_TRUE(TEXT("Expecting the member row to be mapped before the delete."),
				Storage->IsRowAvailable(MemberRow));

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Prefab));

			const RowHandle KeyRow = LookupRow(MemberKey);
			ENTITY_TEST_TRUE(TEXT("Expecting the member key to be unmapped after the delete."),
				KeyRow == InvalidRowHandle || !Storage->IsRowAvailable(KeyRow));
			ENTITY_TEST_FALSE(TEXT("Expecting the class row to be destroyed by the remove."),
				Storage->IsRowAvailable(ClassRow));
			// Cascade destruction of member rows via ChildOf is deferred to the next Mass command
			// flush, so this spec asserts only the synchronous contract above.
		});

		It("SyncReconcilesMemberRowsWithTheCDO", [this]()
		{
			UEntityPrefab* Prefab = CreateTestPrefab(TEXT("SyncMembers"));
			if (!Prefab)
			{
				return;
			}
			CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get());
			const FString MemberKey = TransformMemberKeyFor(*Prefab);
			ENTITY_TEST_EQUAL(TEXT("Expecting no member row while the CDO has no components."),
				LookupRow(MemberKey), InvalidRowHandle);

			// Adding a component after the class row exists models an edit in the prefab editor.
			if (!AddTransformComponentToCDO(*Prefab))
			{
				return;
			}
			SyncVersePathClassMemberRows(*Storage, *Prefab->GeneratedClass.Get());
			const RowHandle MemberRow = LookupRow(MemberKey);
			ENTITY_TEST_TRUE(TEXT("Expecting the sync to add the new member row."),
				Storage->IsRowAvailable(MemberRow));

			verse::entity* CDOEntity = GetMutableDefault<verse::entity>(Prefab->GeneratedClass);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting the generated class to have a CDO entity."), CDOEntity);
			FVersePathRegistryHandleColumn* Handle = Storage->GetColumn<FVersePathRegistryHandleColumn>(MemberRow);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting a registry handle column."), Handle);
			if (!CDOEntity || !Handle)
			{
				return;
			}

			// While the handle is non-zero the row counts as mirror owned and must survive the
			// member's removal from the CDO.
			Handle->Index = 1;
			ENTITY_TEST_TRUE(TEXT("Expecting the component to be removable from the CDO."),
				CDOEntity->RemoveComponentOfType<verse::transform_component>());
			SyncVersePathClassMemberRows(*Storage, *Prefab->GeneratedClass.Get());
			ENTITY_TEST_TRUE(TEXT("Expecting the mirror-owned member row to survive the sync."),
				Storage->IsRowAvailable(MemberRow));

			// With a zero handle the stale row and its mapping must go.
			Handle = Storage->GetColumn<FVersePathRegistryHandleColumn>(MemberRow);
			if (Handle)
			{
				Handle->Index = 0;
			}
			SyncVersePathClassMemberRows(*Storage, *Prefab->GeneratedClass.Get());
			ENTITY_TEST_FALSE(TEXT("Expecting the stale member row to be removed."),
				Storage->IsRowAvailable(MemberRow));
			const RowHandle KeyRow = LookupRow(MemberKey);
			ENTITY_TEST_TRUE(TEXT("Expecting the stale member key to be unmapped."),
				KeyRow == InvalidRowHandle || !Storage->IsRowAvailable(KeyRow));

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Prefab));
		});

		It("EditorComponentAddSyncsMemberRowsWithoutExplicitSync", [this]()
		{
			UEntityPrefab* Prefab = CreateTestPrefab(TEXT("EditTimeSync"));
			if (!Prefab)
			{
				return;
			}
			// The create broadcast seeds the class row; from here the module's property-changed
			// hook must reflect the component add with no direct row-API call in this spec.
			ENTITY_TEST_TRUE(TEXT("Expecting the class row to be seeded by the create broadcast."),
				Storage->IsRowAvailable(LookupRow(NormalizedPathFor(*Prefab))));

			if (!AddTransformComponentToCDO(*Prefab))
			{
				return;
			}
			const RowHandle MemberRow = LookupRow(TransformMemberKeyFor(*Prefab));
			ENTITY_TEST_TRUE(TEXT("Expecting the component add to sync a member row via PostEditChange."),
				Storage->IsRowAvailable(MemberRow));

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Prefab));
		});
	}
}

#undef LOCTEXT_NAMESPACE
#endif // WITH_AUTOMATION_WORKER
