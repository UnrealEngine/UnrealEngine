// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
#include "TransformEntityComponent.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "DataStorage/Features.h"
#include "IVerseAccessSpecifierProvider.h"
#include "TedsVersePathAccess.h"
#include "TedsVersePathClassRow.h"
#include "TedsVersePathRegistry.h"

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
		UEntityPrefab* CreateTestPrefabOfType(
			TSubclassOf<verse::entity> BaseType,
			FString Name,
			const FString& PackagePath = TEXT("/SceneGraphTests"))
		{
			FString PackageName;
			MakeGloballyUniqueTestAssetPathName(PackagePath, PackageName, Name);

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
			return ResolveVersePathRow(*Storage, NormalizedPath).GetValueOr(FTedsRowHandle{});
		}

		void RemoveTestRow(const FString& NormalizedPath)
		{
			const RowHandle Row = LookupRow(NormalizedPath);
			RemoveVersePathRowMappingForTesting(*Storage, NormalizedPath);
			if (Row != InvalidRowHandle && Storage->IsRowAvailable(Row))
			{
				Storage->RemoveRow(Row);
			}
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

		It("CreatesClassRowWithAccessLevels", [this]()
		{
			UEntityPrefab* Prefab = CreateTestPrefab(TEXT("CreateRow"));
			if (!Prefab)
			{
				return;
			}

			const RowHandle Row = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get()).GetValueOr(InvalidRowHandle);
			ENTITY_TEST_TRUE(TEXT("Expecting the created row to be available."), Storage->IsRowAvailable(Row));
			ENTITY_TEST_TRUE(TEXT("Expecting a class row."),
				GetVersePathKind(*Storage, Row).GetValueOr(EVersePathKind::Undetermined) == EVersePathKind::Class);

			const TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> ReadAccess =
				GetVersePathAccess(*Storage, Row, EVersePathAccessSetting::Read);
			ENTITY_TEST_TRUE(TEXT("Expecting a read access level."), ReadAccess.HasValue());
			const TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> ConstructAccess =
				GetVersePathAccess(*Storage, Row, EVersePathAccessSetting::Construct);
			ENTITY_TEST_TRUE(TEXT("Expecting a constructor access level."), ConstructAccess.HasValue());
			if (!ReadAccess.HasValue() || !ConstructAccess.HasValue())
			{
				return;
			}
			ENTITY_TEST_EQUAL(TEXT("Expecting read access set Public."), ReadAccess.GetValue(), EVerseAccessLevel::Public);
			ENTITY_TEST_EQUAL(TEXT("Expecting constructor access set Internal."), ConstructAccess.GetValue(), EVerseAccessLevel::Internal);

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

			const RowHandle Row = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get(), Params).GetValueOr(InvalidRowHandle);
			const TOptional<EVerseAccessLevel> ReadAccess =
				FindVersePathAccess(*Storage, Row, EVersePathAccessSetting::Read).GetValueOr(TOptional<EVerseAccessLevel>());
			ENTITY_TEST_TRUE(TEXT("Expecting the row to hold its own read access level."), ReadAccess.IsSet());
			if (!ReadAccess.IsSet())
			{
				return;
			}
			ENTITY_TEST_EQUAL(TEXT("Expecting the caller's level, not the default."),
				ReadAccess.GetValue(), EVerseAccessLevel::Internal);
			ENTITY_TEST_TRUE(TEXT("Expecting the row to be marked authored."),
				IsVersePathAccessAuthored(*Storage, Row).GetValueOr(false));

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Prefab));
		});

		It("DoesNotMarkRowAuthoredForDefaultParams", [this]()
		{
			UEntityPrefab* Prefab = CreateTestPrefab(TEXT("DefaultParams"));
			if (!Prefab)
			{
				return;
			}

			const RowHandle Row = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get()).GetValueOr(InvalidRowHandle);
			ENTITY_TEST_TRUE(TEXT("Expecting the class row to be created."), Storage->IsRowAvailable(Row));
			ENTITY_TEST_FALSE(TEXT("Expecting a defaulted row NOT to be marked authored."),
				IsVersePathAccessAuthored(*Storage, Row).GetValueOr(true));

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Prefab));
		});

		It("CreatesReadGrantRelationsForScopedAuthoredPolicy", [this]()
		{
			UEntityPrefab* Prefab = CreateTestPrefab(TEXT("ScopedParams"));
			if (!Prefab)
			{
				return;
			}

			// Only a module can be granted access, so grant the module that contains the prefab.
			const FString ModulePath = GetParentVersePath(NormalizedPathFor(*Prefab));
			FVersePathClassRowParams Params;
			Params.ReadAccess = EVerseAccessLevel::Scoped;
			Params.bAuthored = true;
			Params.ReadGrantPaths.Add(ModulePath);

			const RowHandle Row = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get(), Params).GetValueOr(InvalidRowHandle);
			const RowHandle GranteeRow = LookupRow(ModulePath);
			ENTITY_TEST_TRUE(TEXT("Expecting the module to have a row."), Storage->IsRowAvailable(GranteeRow));

			const TValueOrError<TArray<RowHandle>, UE::UnifiedError::FError> Grantees =
				GetVersePathAccessGranteeRows(*Storage, Row, EVersePathAccessSetting::Read);
			ENTITY_TEST_TRUE(TEXT("Expecting the read grants to be readable."), Grantees.HasValue());
			ENTITY_TEST_TRUE(TEXT("Expecting a read grant to the module row."),
				Grantees.HasValue() && Grantees.GetValue().Contains(GranteeRow));

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Prefab));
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

			const RowHandle ParentRow = CreateVersePathClassRow(*Storage, *ParentClass.Get()).GetValueOr(InvalidRowHandle);
			const RowHandle ChildARow = CreateVersePathClassRow(*Storage, *ChildA->GeneratedClass.Get()).GetValueOr(InvalidRowHandle);
			const RowHandle ChildBRow = CreateVersePathClassRow(*Storage, *ChildB->GeneratedClass.Get()).GetValueOr(InvalidRowHandle);

			ENTITY_TEST_TRUE(TEXT("Expecting the first child to remain related to the shared parent."),
				IsVersePathSubClassForTesting(*Storage, ChildARow, ParentRow));
			ENTITY_TEST_TRUE(TEXT("Expecting the second child to be related to the shared parent."),
				IsVersePathSubClassForTesting(*Storage, ChildBRow, ParentRow));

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
			const RowHandle OriginalRow = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get()).GetValueOr(InvalidRowHandle);
			ENTITY_TEST_TRUE(TEXT("Expecting the class row to be created."), Storage->IsRowAvailable(OriginalRow));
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

			const RowHandle NewRow = RenameVersePathClassRow(*Storage, OldPath, *Prefab->GeneratedClass.Get()).GetValueOr(InvalidRowHandle);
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
			const RowHandle ARow = CreateVersePathClassRow(*Storage, *A->GeneratedClass.Get()).GetValueOr(InvalidRowHandle);
			CreateVersePathClassRow(*Storage, *B->GeneratedClass.Get());
			const FString APath = NormalizedPathFor(*A);

			// Ask to move A onto B's still-occupied path by passing B's class as the destination.
			const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> Result = RenameVersePathClassRow(*Storage, APath, *B->GeneratedClass.Get());
			ENTITY_TEST_TRUE(TEXT("Expecting the rename to be refused because the destination is taken."),
				Result.HasError() && Result.GetError() == VersePathRegistry::VersePathOccupied);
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

			const RowHandle Row = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get()).GetValueOr(InvalidRowHandle);
			ENTITY_TEST_FALSE(TEXT("Expecting the first create NOT to mark the row authored."),
				IsVersePathAccessAuthored(*Storage, Row).GetValueOr(true));

			FVersePathClassRowParams Params;
			Params.ReadAccess = EVerseAccessLevel::Internal;
			Params.ConstructorAccess = EVerseAccessLevel::Internal;
			Params.bAuthored = true;

			// A class row that was never compile-adopted has Params set in place rather than being returned untouched.
			const RowHandle SecondRow =
				CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get(), Params).GetValueOr(InvalidRowHandle);
			ENTITY_TEST_EQUAL(TEXT("Expecting the same row to be reused."), SecondRow, Row);

			const TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> ReadAccess =
				GetVersePathAccess(*Storage, Row, EVersePathAccessSetting::Read);
			ENTITY_TEST_TRUE(TEXT("Expecting a read access level."), ReadAccess.HasValue());
			if (!ReadAccess.HasValue())
			{
				return;
			}
			ENTITY_TEST_EQUAL(TEXT("Expecting the second create to apply the caller's level."),
				ReadAccess.GetValue(), EVerseAccessLevel::Internal);
			ENTITY_TEST_TRUE(TEXT("Expecting the second create to mark the row authored."),
				IsVersePathAccessAuthored(*Storage, Row).GetValueOr(false));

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
			Params.bAuthored = true;
			Params.ReadGrantPaths.Add(StubPath);
			CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get(), Params);

			const RowHandle StubRow = LookupRow(StubPath);
			ENTITY_TEST_TRUE(TEXT("Expecting the grant target stub to have been minted."),
				Storage->IsRowAvailable(StubRow));

			const TValueOrError<void, UE::UnifiedError::FError> RemoveResult = RemoveVersePathClassRow(*Storage, StubPath);
			ENTITY_TEST_TRUE(TEXT("Expecting Remove to refuse the stub, it is not a class row."),
				RemoveResult.HasError() && RemoveResult.GetError() == VersePathRegistry::NotAClassRow);
			ENTITY_TEST_TRUE(TEXT("Expecting the stub to survive."), Storage->IsRowAvailable(StubRow));

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Prefab));
			// The stub is a sibling of the class row, so removing the class row leaves it behind.
			RemoveVersePathRowMappingForTesting(*Storage, StubPath);
			Storage->RemoveRow(StubRow);
		});

		It("CreateMakesItsFolderStubsModules", [this]()
		{
			const FString OuterFolder = TEXT("Outer") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
			const FString InnerFolder = TEXT("Inner") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
			const FString PackagePath = FPaths::Combine(TEXT("/SceneGraphTests"), OuterFolder, InnerFolder);
			UEntityPrefab* Prefab = CreateTestPrefabOfType(verse::entity::StaticClass(), TEXT("FolderClass"), PackagePath);
			if (!Prefab)
			{
				return;
			}

			FVersePathClassRowParams Params;
			Params.ReadAccess = EVerseAccessLevel::Internal;
			Params.bAuthored = true;
			const RowHandle ClassRow = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get(), Params).GetValueOr(InvalidRowHandle);
			ENTITY_TEST_TRUE(TEXT("Expecting the class row to be created."), Storage->IsRowAvailable(ClassRow));

			const FString ClassPath = NormalizedPathFor(*Prefab);
			const FString InnerPath = GetParentVersePath(ClassPath);
			const FString OuterPath = GetParentVersePath(InnerPath);
			const RowHandle InnerRow = LookupRow(InnerPath);
			const RowHandle OuterRow = LookupRow(OuterPath);
			ENTITY_TEST_TRUE(TEXT("Expecting both folder rows to exist."), Storage->IsRowAvailable(InnerRow) && Storage->IsRowAvailable(OuterRow));
			const RowHandle InnerParentRow = GetVersePathParentRow(*Storage, InnerRow).GetValueOr(FTedsRowHandle{});
			ENTITY_TEST_EQUAL(TEXT("Expecting the inner folder to sit under the outer folder."), InnerParentRow, OuterRow);

			// Otherwise access checks would treat the class as part of the module above.
			for (const RowHandle FolderRow : {InnerRow, OuterRow})
			{
				ENTITY_TEST_TRUE(TEXT("Expecting the folder to be a module before any compile."),
					GetVersePathKind(*Storage, FolderRow).GetValueOr(EVersePathKind::Undetermined) == EVersePathKind::Module);

				// An unset level reads back as Internal, so Public means the stub set it.
				const TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> FolderAccess =
					GetVersePathAccess(*Storage, FolderRow, EVersePathAccessSetting::Read);
				ENTITY_TEST_TRUE(TEXT("Expecting the folder to have a read access level."), FolderAccess.HasValue());
				ENTITY_TEST_EQUAL(TEXT("Expecting the folder stub to default to public."), FolderAccess.GetValue(), EVerseAccessLevel::Public);
			}

			RemoveVersePathClassRow(*Storage, ClassPath);
			RemoveTestRow(InnerPath);
			RemoveTestRow(OuterPath);
		});

		It("InternalClassInAnUncompiledFolderIsHiddenFromTheParentModule", [this]()
		{
			// Verse shows an internal definition only to its own module and modules nested in it. Folders are modules even before a compile.
			IVerseAccessSpecifierProvider* AccessProvider = GetVerseAccessSpecifierProvider();
			ENTITY_TEST_NOT_NULL(TEXT("Expecting the access provider to be available."), AccessProvider);

			const FString OuterFolder = TEXT("Outer") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
			const FString InnerFolder = TEXT("Inner") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
			const FString PackagePath = FPaths::Combine(TEXT("/SceneGraphTests"), OuterFolder, InnerFolder);
			UEntityPrefab* InternalPrefab = CreateTestPrefabOfType(verse::entity::StaticClass(), TEXT("InternalClass"), PackagePath);
			UEntityPrefab* PublicPrefab = CreateTestPrefabOfType(verse::entity::StaticClass(), TEXT("PublicClass"), PackagePath);
			if (!InternalPrefab || !PublicPrefab)
			{
				return;
			}

			FVersePathClassRowParams InternalParams;
			InternalParams.ReadAccess = EVerseAccessLevel::Internal;
			InternalParams.bAuthored = true;
			const RowHandle InternalRow =
				CreateVersePathClassRow(*Storage, *InternalPrefab->GeneratedClass.Get(), InternalParams).GetValueOr(InvalidRowHandle);

			FVersePathClassRowParams PublicParams;
			PublicParams.ReadAccess = EVerseAccessLevel::Public;
			PublicParams.bAuthored = true;
			const RowHandle PublicRow =
				CreateVersePathClassRow(*Storage, *PublicPrefab->GeneratedClass.Get(), PublicParams).GetValueOr(InvalidRowHandle);
			ENTITY_TEST_TRUE(TEXT("Expecting both class rows to be created."),
				Storage->IsRowAvailable(InternalRow) && Storage->IsRowAvailable(PublicRow));

			const FString InnerPath = GetParentVersePath(NormalizedPathFor(*InternalPrefab));
			const FString OuterPath = GetParentVersePath(InnerPath);
			const RowHandle InnerRow = LookupRow(InnerPath);
			const RowHandle OuterRow = LookupRow(OuterPath);

			auto CanRead = [this, AccessProvider](RowHandle ScopeRow, RowHandle TargetRow) -> bool
			{
				const FVerseAccessResult Result = AccessProvider->CanRead(*Storage, ScopeRow, TargetRow);
				return Result.HasValue() && Result.GetValue().bAllowed;
			};
			ENTITY_TEST_TRUE(TEXT("Expecting the internal class to be readable from its own folder."), CanRead(InnerRow, InternalRow));
			ENTITY_TEST_FALSE(TEXT("Expecting the internal class to be hidden from the parent folder."), CanRead(OuterRow, InternalRow));

			// Rules out the folders themselves hiding the class.
			ENTITY_TEST_TRUE(TEXT("Expecting a public class in the same folder to be readable from the parent folder."),
				CanRead(OuterRow, PublicRow));

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*InternalPrefab));
			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*PublicPrefab));
			RemoveTestRow(InnerPath);
			RemoveTestRow(OuterPath);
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

			const RowHandle ClassRow = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get()).GetValueOr(InvalidRowHandle);
			const FString MemberKey = TransformMemberKeyFor(*Prefab);
			const RowHandle MemberRow = LookupRow(MemberKey);
			ENTITY_TEST_TRUE(TEXT("Expecting the member key to map to an available row."),
				Storage->IsRowAvailable(MemberRow));
			ENTITY_TEST_TRUE(TEXT("Expecting a Data kind field row."),
				GetVersePathKind(*Storage, MemberRow).GetValueOr(EVersePathKind::Undetermined) == EVersePathKind::Field);

			const TOptional<EVerseAccessLevel> ReadAccess =
				FindVersePathAccess(*Storage, MemberRow, EVersePathAccessSetting::Read).GetValueOr(TOptional<EVerseAccessLevel>());
			ENTITY_TEST_TRUE(TEXT("Expecting the member row to hold its own read access level."), ReadAccess.IsSet());
			if (!ReadAccess.IsSet())
			{
				return;
			}
			ENTITY_TEST_EQUAL(TEXT("Expecting the compile path's Internal default."),
				ReadAccess.GetValue(), EVerseAccessLevel::Internal);
			ENTITY_TEST_FALSE(TEXT("Expecting the row to be seeded, not owned by a Verse compile."),
				HasVersePathRegistryHandleForTesting(*Storage, MemberRow));

			ENTITY_TEST_EQUAL(TEXT("Expecting the member row's parent to be the class row."),
				GetVersePathParentRow(*Storage, MemberRow).GetValueOr(InvalidRowHandle), ClassRow);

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
			ENTITY_TEST_EQUAL(TEXT("Expecting the old member key to no longer resolve to a row."), OldKeyRow, InvalidRowHandle);

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Prefab));
		});

		It("RemoveUnmapsMemberRows", [this]()
		{
			UEntityPrefab* Prefab = CreateTestPrefab(TEXT("RemoveMembers"));
			if (!Prefab || !AddTransformComponentToCDO(*Prefab))
			{
				return;
			}
			const RowHandle ClassRow = CreateVersePathClassRow(*Storage, *Prefab->GeneratedClass.Get()).GetValueOr(InvalidRowHandle);
			const FString MemberKey = TransformMemberKeyFor(*Prefab);
			const RowHandle MemberRow = LookupRow(MemberKey);
			ENTITY_TEST_TRUE(TEXT("Expecting the member row to be mapped before the delete."),
				Storage->IsRowAvailable(MemberRow));

			RemoveVersePathClassRow(*Storage, NormalizedPathFor(*Prefab));

			const RowHandle KeyRow = LookupRow(MemberKey);
			ENTITY_TEST_EQUAL(TEXT("Expecting the member key to no longer resolve to a row after the delete."), KeyRow, InvalidRowHandle);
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
			if (!CDOEntity)
			{
				return;
			}

			// While the row is owned by a Verse compile it must survive the member's removal from the CDO.
			SetVersePathRegistryHandleForTesting(*Storage, MemberRow, /*bHasRegistryHandle=*/ true);
			ENTITY_TEST_TRUE(TEXT("Expecting the component to be removable from the CDO."),
				CDOEntity->RemoveComponentOfType<verse::transform_component>());
			SyncVersePathClassMemberRows(*Storage, *Prefab->GeneratedClass.Get());
			ENTITY_TEST_TRUE(TEXT("Expecting the compile-owned member row to survive the sync."),
				Storage->IsRowAvailable(MemberRow));

			// Once it isn't, the stale row and its mapping must go.
			SetVersePathRegistryHandleForTesting(*Storage, MemberRow, /*bHasRegistryHandle=*/ false);
			SyncVersePathClassMemberRows(*Storage, *Prefab->GeneratedClass.Get());
			ENTITY_TEST_FALSE(TEXT("Expecting the stale member row to be removed."),
				Storage->IsRowAvailable(MemberRow));
			const RowHandle KeyRow = LookupRow(MemberKey);
			ENTITY_TEST_EQUAL(TEXT("Expecting the stale member key to no longer resolve to a row."), KeyRow, InvalidRowHandle);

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
