// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "AccessSpecifier/VerseAccessUtil.h"
#include "Component.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "DataStorage/Scope/EditorDataScopeColumns.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementWorldInterface.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "EntityTestUtils.h"
#include "EntityTypedElementInterfaces.h"
#include "EntityTypedElementSupport.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "HAL/IConsoleManager.h"
#include "IVerseAccessSpecifierProvider.h"
#include "Internationalization/Text.h"
#include "LevelEntity.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ITransactionObjectAnnotation.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/StringOutputDevice.h"
#include "ObjectTools.h"
#include "Runtime/CoreUObject/Internal/UObject/UObjectArchetypeHelper.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "TedsVersePathAccess.h"
#include "TedsVersePathRegistry.h"
#include "Templates/SubclassOf.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "TransformEntityComponent.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/OverridableManager.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/Package.h"
#include "UObject/PackageReload.h"
#include "UObject/UObjectGlobals.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

#define LOCTEXT_NAMESPACE "VerseAccessProviderTests"

namespace FVerseAccessProviderTests
{
	using namespace UE::Editor::DataStorage;

	struct FMappedKey
	{
		FName Domain;
		FMapKey Key;
	};

	struct FPathRowSnapshotEntry
	{
		FString Path;
		RowHandle BeforeRow = InvalidRowHandle;
	};

	using FPathRowSnapshot = TArray<FPathRowSnapshotEntry>;

	/** What an Expect helper expects a query to answer. NotAllowed covers both a denial and a query that couldn't be answered. */
	enum class EExpectedAccess : uint8
	{
		Allowed,
		NotAllowed
	};

	bool IsAllowed(const FVerseAccessResult& Result)
	{
		return Result.HasValue() && Result.GetValue().bAllowed;
	}

	bool IsDenied(const FVerseAccessResult& Result, EVerseAccessDenial Reason)
	{
		return Result.HasValue() && !Result.GetValue().bAllowed && Result.GetValue().Denial.Reason == Reason;
	}

	bool IsError(const FVerseAccessResult& Result, EVerseAccessError Reason)
	{
		return Result.HasError() && Result.GetError().Reason == Reason;
	}

	EExpectedAccess ToExpectedAccess(const FVerseAccessResult& Result)
	{
		return IsAllowed(Result) ? EExpectedAccess::Allowed : EExpectedAccess::NotAllowed;
	}

	struct FRegisteredClass
	{
		UEntityPrefab* Prefab = nullptr;
		UClass* Class = nullptr;
		RowHandle VerseRow = InvalidRowHandle;
		RowHandle TypeRow = InvalidRowHandle;
		FString Path;
	};

	struct FSharedClassMapping
	{
		const UClass* Class = nullptr;
		FString Path;
		RowHandle VerseRow = InvalidRowHandle;
		RowHandle TypeRow = InvalidRowHandle;
	};

	struct FScopedExternalPackage
	{
		FScopedExternalPackage(UObject& InObject, UPackage* Package)
			: Object(InObject)
			, OriginalPackage(InObject.GetExternalPackage())
		{
			Object.SetExternalPackage(Package);
		}

		~FScopedExternalPackage()
		{
			Object.SetExternalPackage(OriginalPackage);
		}

		UObject& Object;
		UPackage* OriginalPackage;
	};

	static void MakeGloballyUniqueTestAssetPathName(const FString& Path, FString& PackageName, FString& Name)
	{
		Name = Name + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		PackageName = Path / Name;
	}

	BEGIN_DEFINE_SPEC(FVerseAccessProviderTestFixture, "SceneGraph.VerseAccessProvider",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

		TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext = nullptr;
		UWorld* OtherWorld = nullptr;
		ICoreProvider* Storage = nullptr;
		ICompatibilityProvider* Compatibility = nullptr;
		IVerseAccessSpecifierProvider* Provider = nullptr;

		FString RunId;
		FString DomainPath;
		FString ModuleAPath;
		FString ModuleAChildPath;
		FString ModuleBPath;
		FString EpicDomainPath;
		FString EpicModulePath;
		RowHandle DomainRow = InvalidRowHandle;
		RowHandle ModuleARow = InvalidRowHandle;
		RowHandle ModuleAChildRow = InvalidRowHandle;
		RowHandle ModuleBRow = InvalidRowHandle;
		RowHandle EpicDomainRow = InvalidRowHandle;
		RowHandle EpicModuleRow = InvalidRowHandle;

		RelationTypeHandle TypeInheritsFromRelation = InvalidRelationTypeHandle;

		TArray<RowHandle> RowsToRemove;
		TArray<RowHandle> ScopeRowsToRemove;
		TArray<FMappedKey> MappingsToRemove;
		TArray<FString> VersePathsToUnmap;
		TArray<UObject*> Assets;
		TArray<UObject*> RootedObjects;
		TArray<UObject*> CachedArchetypeObjects;
		TArray<UObject*> OverrideObjects;
		FPathRowSnapshot SharedPathSnapshot;
		TArray<FSharedClassMapping> SharedClassMappings;
		bool bRegisteredTestMountPoint = false;
		bool bReady = false;

		static FString TestMountContentDir()
		{
			return FPaths::ProjectIntermediateDir() / TEXT("SceneGraphTestsAutomation/");
		}

		FString MakeSyntheticPath(const TCHAR* Suffix) const
		{
			return FString::Printf(TEXT("/accessprovidertests%s.com/%s"), *RunId, Suffix);
		}

		TableHandle RequireTable(FName TableName)
		{
			const TableHandle Table = Storage->FindTable(TableName);
			if (Table == InvalidTableHandle)
			{
				AddError(FString::Printf(TEXT("Expected table '%s' to be registered."), *TableName.ToString()));
			}
			return Table;
		}

		RowHandle AddTrackedRow(FName TableName)
		{
			const TableHandle Table = RequireTable(TableName);
			if (Table == InvalidTableHandle)
			{
				return InvalidRowHandle;
			}

			const RowHandle Row = Storage->AddRow(Table);
			RowsToRemove.Add(Row);
			return Row;
		}

		RowHandle AddEditingScope(FStringView Path, RowHandle RootRow)
		{
			const RowHandle ScopeRow = Storage->AddScopeRow(TEXT("VerseAccessProviderTest"), InvalidRowHandle);
			ScopeRowsToRemove.Add(ScopeRow);
			FEditingVerseScopeStack ScopeStack;
			FEditingVerseScopeEntry& Entry = ScopeStack.Stack.AddDefaulted_GetRef();
			Entry.VersePath = FString(Path);
			Entry.RootRow = RootRow;
			Storage->SetScopeData<FEditingVerseScopeStack>(ScopeRow, MoveTemp(ScopeStack));
			return ScopeRow;
		}

		void TrackMapping(FName Domain, FMapKey Key)
		{
			MappingsToRemove.Add(FMappedKey{ Domain, MoveTemp(Key) });
		}

		bool RequireReady()
		{
			if (!bReady)
			{
				AddError(TEXT("Verse access provider fixture did not finish setup."));
				return false;
			}
			return true;
		}

		RowHandle LookupPathRow(FStringView Path) const
		{
			return ResolveVersePathRow(*Storage, Path).GetValueOr(FTedsRowHandle{});
		}

		FPathRowSnapshot SnapshotPathRows(TConstArrayView<FString> Paths) const
		{
			FPathRowSnapshot Snapshot;
			Snapshot.Reserve(Paths.Num());
			for (const FString& Path : Paths)
			{
				Snapshot.Add(FPathRowSnapshotEntry{
					.Path = Path,
					.BeforeRow = LookupPathRow(Path),
				});
			}
			return Snapshot;
		}

		FPathRowSnapshot SnapshotSharedRootRows() const
		{
			const FString Paths[] =
			{
				TEXT("/fortnite.com"),
				TEXT("/fortnite.com/SceneGraphTests"),
				TEXT("/fortnite.com/scenegraphtests"),
			};
			return SnapshotPathRows(Paths);
		}

		FPathRowSnapshot SnapshotAnticipatedFactoryAncestors() const
		{
			const FString UniqueModulePath = FString::Printf(TEXT("/fortnite.com/SceneGraphTests/AccessProvider%s"), *RunId);
			const FString LowerUniqueModulePath = FString::Printf(TEXT("/fortnite.com/scenegraphtests/AccessProvider%s"), *RunId);
			const FString Paths[] =
			{
				TEXT("/fortnite.com"),
				TEXT("/fortnite.com/SceneGraphTests"),
				TEXT("/fortnite.com/scenegraphtests"),
				UniqueModulePath,
				LowerUniqueModulePath,
			};

			return SnapshotPathRows(Paths);
		}

		const FPathRowSnapshotEntry* FindSnapshotEntry(const FPathRowSnapshot& Snapshot, const FString& Path) const
		{
			return Snapshot.FindByPredicate(
				[&Path](const FPathRowSnapshotEntry& Entry)
				{
					return Entry.Path.Equals(Path, ESearchCase::CaseSensitive);
				});
		}

		void TrackPathRowCreatedSinceSnapshot(const FString& Path, const FPathRowSnapshot& Snapshot)
		{
			const FPathRowSnapshotEntry* Entry = FindSnapshotEntry(Snapshot, Path);
			const RowHandle BeforeRow = Entry ? Entry->BeforeRow : InvalidRowHandle;
			const RowHandle AfterRow = LookupPathRow(Path);
			if ((BeforeRow == InvalidRowHandle || !Storage->IsRowAvailable(BeforeRow))
				&& AfterRow != InvalidRowHandle
				&& Storage->IsRowAvailable(AfterRow))
			{
				RowsToRemove.AddUnique(AfterRow);
				VersePathsToUnmap.Add(Path);
			}
		}

		void TrackRowsCreatedSinceFactorySnapshot(const FPathRowSnapshot& Snapshot)
		{
			for (const FPathRowSnapshotEntry& Entry : Snapshot)
			{
				TrackPathRowCreatedSinceSnapshot(Entry.Path, Snapshot);
			}
		}

		RowHandle AddPathRow(EVersePathKind Kind, const FString& Path, RowHandle ParentRow = InvalidRowHandle)
		{
			const RowHandle Row = AddVersePathRowForTesting(*Storage, Kind, Path, ParentRow);
			if (Row == InvalidRowHandle)
			{
				AddError(FString::Printf(TEXT("Failed to stage synthetic Verse path '%s'; it may already map to a live row."), *Path));
				return InvalidRowHandle;
			}
			RowsToRemove.Add(Row);
			VersePathsToUnmap.Add(Path);
			return Row;
		}

		RowHandle AddDomainRow(const FString& Path, bool bEpicInternal = false)
		{
			const RowHandle Row = AddPathRow(EVersePathKind::Domain, Path);
			if (bEpicInternal && Row != InvalidRowHandle)
			{
				SetVersePathFlagForTesting(*Storage, Row, EVersePathFlag::EpicInternalScope, /*bSet=*/ true);
			}
			return Row;
		}

		RowHandle AddModuleRow(const FString& Path, RowHandle ParentRow)
		{
			return AddPathRow(EVersePathKind::Module, Path, ParentRow);
		}

		// Stages access as a compile writes it, so any level Verse allows can be staged, not only the ones editors offer.
		void StagePathAccess(RowHandle Row, EVersePathAccessSetting Setting, const FVerseAccessSpecifier& Access)
		{
			SetCompiledVersePathAccessForTesting(*Storage, Row, Setting, Access);
			SetVersePathAccessAuthoredForTesting(*Storage, Row, /*bAuthored=*/ true);
		}

		void SetPathReadAccess(RowHandle Row, EVerseAccessLevel ReadAccess)
		{
			StagePathAccess(Row, EVersePathAccessSetting::Read, FVerseAccessSpecifier(ReadAccess));
		}

		void SetClassAccess(RowHandle Row, EVerseAccessLevel ReadAccess, EVerseAccessLevel ConstructorAccess = EVerseAccessLevel::Public)
		{
			SetPathReadAccess(Row, ReadAccess);
			StagePathAccess(Row, EVersePathAccessSetting::Construct, FVerseAccessSpecifier(ConstructorAccess));
		}

		void ReparentPathRow(RowHandle Row, RowHandle ParentRow)
		{
			SetVersePathParentRowForTesting(*Storage, Row, ParentRow);
		}

		UEntityPrefab* CreateTestPrefab(FString Name, TSubclassOf<verse::entity> BaseType = verse::entity::StaticClass())
		{
			FString PackageName;
			MakeGloballyUniqueTestAssetPathName(
				FString::Printf(TEXT("/SceneGraphTests/AccessProvider%s"), *RunId),
				PackageName,
				Name);

			const FPathRowSnapshot FactoryAncestorSnapshot = SnapshotAnticipatedFactoryAncestors();
			UEntityPrefab* Prefab = UE::SceneGraphUtil::CreatePrefabOfType(BaseType, Name, PackageName);
			TrackRowsCreatedSinceFactorySnapshot(FactoryAncestorSnapshot);
			if (!Prefab)
			{
				AddError(TEXT("Expected prefab to be valid."));
				return nullptr;
			}
			Assets.Add(Prefab);

			if (!Prefab->GeneratedClass)
			{
				AddError(TEXT("Expected prefab to have a generated class."));
				return nullptr;
			}
			if (!Prefab->GeneratedClass->GetVersePath().IsValid())
			{
				AddError(TEXT("Expected the prefab generated class to have a Verse path."));
				return nullptr;
			}
			const FString ClassPath = NormalizedPathFor(*Prefab->GeneratedClass.Get());
			TrackPathRowCreatedSinceSnapshot(ClassPath, FactoryAncestorSnapshot);
			TrackOwnedVersePathAncestors(ClassPath, FactoryAncestorSnapshot);
			TrackTypeRowForClassIfPresent(*Prefab->GeneratedClass.Get());
			return Prefab;
		}

		void TrackOwnedVersePathAncestors(FStringView LeafPath, const FPathRowSnapshot& Snapshot)
		{
			FString AncestorPath = GetParentVersePath(LeafPath);
			while (!AncestorPath.IsEmpty())
			{
				if (AncestorPath.Contains(RunId) || FindSnapshotEntry(Snapshot, AncestorPath) != nullptr)
				{
					TrackPathRowCreatedSinceSnapshot(AncestorPath, Snapshot);
				}
				AncestorPath = GetParentVersePath(AncestorPath);
			}
		}

		FString NormalizedPathFor(const UClass& Class) const
		{
			return NormalizeVersePathForLookup(Class.GetVersePath().ToString());
		}

		void TrackTypeRowForClassIfPresent(const UClass& Class)
		{
			const RowHandle TypeRow = Storage->LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKeyView(&Class));
			if (TypeRow != InvalidRowHandle && Storage->IsRowAvailable(TypeRow))
			{
				RowsToRemove.AddUnique(TypeRow);
				TrackMapping(TypeInfo::TypeMappingDomain, FMapKey(&Class));
			}
		}

		FRegisteredClass RegisterClassInModule(UEntityPrefab& Prefab, RowHandle ParentModule, EVerseAccessLevel ReadAccess = EVerseAccessLevel::Public)
		{
			FRegisteredClass Result;
			Result.Prefab = &Prefab;
			Result.Class = Prefab.GeneratedClass.Get();
			Result.Path = NormalizedPathFor(*Result.Class);

			RowHandle Row = LookupPathRow(Result.Path);
			if (Row == InvalidRowHandle)
			{
				Row = AddPathRow(EVersePathKind::Class, Result.Path, ParentModule);
			}
			else
			{
				RowsToRemove.AddUnique(Row);
				VersePathsToUnmap.Add(Result.Path);
			}

			TestTrue(TEXT("Expected the staged class row to be a Class."),
				GetVersePathKind(*Storage, Row).GetValueOr(EVersePathKind::Undetermined) == EVersePathKind::Class);
			ReparentPathRow(Row, ParentModule);
			SetClassAccess(Row, ReadAccess);
			// Staged rows stand in for compiled classes, so they start unauthored.
			SetVersePathAccessAuthoredForTesting(*Storage, Row, /*bAuthored=*/ false);
			SetVersePathFlagForTesting(*Storage, Row, EVersePathFlag::EpicInternalScope, /*bSet=*/ false);

			Result.VerseRow = Row;
			return Result;
		}

		void RegisterSubclass(const FRegisteredClass& Child, const FRegisteredClass& Parent)
		{
			AddVersePathSubClassForTesting(*Storage, Child.VerseRow, Parent.VerseRow);
		}

		void SetTypeColumns(RowHandle TypeRow, const UClass& Class, const FString& VersePath)
		{
			Storage->AddColumn<FTypeInfoTag>(TypeRow);
			Storage->AddColumn<FClassTypeInfoTag>(TypeRow);
			if (FTypedElementClassTypeInfoColumn* ClassColumn = Storage->GetColumn<FTypedElementClassTypeInfoColumn>(TypeRow))
			{
				ClassColumn->TypeInfo = &Class;
			}
			else
			{
				Storage->AddColumn(TypeRow, FTypedElementClassTypeInfoColumn{ .TypeInfo = &Class });
			}

			if (FTypeInfoVersePathColumn* VersePathColumn = Storage->GetColumn<FTypeInfoVersePathColumn>(TypeRow))
			{
				VersePathColumn->VersePath = FText::FromString(VersePath);
			}
			else
			{
				Storage->AddColumn(TypeRow, FTypeInfoVersePathColumn{ .VersePath = FText::FromString(VersePath) });
			}
		}

		RowHandle RegisterTypeForClass(const FRegisteredClass& ClassInfo)
		{
			if (ClassInfo.Class == nullptr)
			{
				return InvalidRowHandle;
			}

			const RowHandle Existing = Storage->LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKeyView(ClassInfo.Class));
			if (Existing != InvalidRowHandle && Storage->IsRowAvailable(Existing))
			{
				RowsToRemove.AddUnique(Existing);
				TrackMapping(TypeInfo::TypeMappingDomain, FMapKey(ClassInfo.Class));
				SetTypeColumns(Existing, *ClassInfo.Class, ClassInfo.Path);
				return Existing;
			}

			const RowHandle TypeRow = AddTrackedRow(TypeInfo::TypeTableName);
			Storage->MapRow(TypeInfo::TypeMappingDomain, FMapKey(ClassInfo.Class), TypeRow);
			TrackMapping(TypeInfo::TypeMappingDomain, FMapKey(ClassInfo.Class));
			SetTypeColumns(TypeRow, *ClassInfo.Class, ClassInfo.Path);
			return TypeRow;
		}

		FRegisteredClass RegisterComponentClass()
		{
			FRegisteredClass Result;
			Result.Class = verse::transform_component::StaticClass();
			Result.Path = NormalizedPathFor(*Result.Class);
			Result.VerseRow = LookupPathRow(Result.Path);
			Result.TypeRow = Storage->LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKeyView(Result.Class));
			SharedClassMappings.Add(FSharedClassMapping{
				.Class = Result.Class,
				.Path = Result.Path,
				.VerseRow = Result.VerseRow,
				.TypeRow = Result.TypeRow,
			});

			if (Result.VerseRow == InvalidRowHandle)
			{
				Result.VerseRow = AddPathRow(EVersePathKind::Class, Result.Path, ModuleARow);
				SetClassAccess(Result.VerseRow, EVerseAccessLevel::Public);
			}
			if (Result.TypeRow == InvalidRowHandle)
			{
				Result.TypeRow = RegisterTypeForClass(Result);
			}
			TestTrue(TEXT("Expected native component Verse row to be available."), Storage->IsRowAvailable(Result.VerseRow));
			TestTrue(TEXT("Expected native component TypeInfo row to be available."), Storage->IsRowAvailable(Result.TypeRow));
			return Result;
		}

		RowHandle AddObjectRow(UObject& Object, bool bClassDefaultObject = false)
		{
			const RowHandle Row = AddTrackedRow(FName("Editor_StandardUObjectTable"));
			if (Row == InvalidRowHandle)
			{
				return InvalidRowHandle;
			}
			if (FTypedElementUObjectColumn* ObjectColumn = Storage->GetColumn<FTypedElementUObjectColumn>(Row))
			{
				ObjectColumn->Object = &Object;
			}
			else
			{
				Storage->AddColumn(Row, FTypedElementUObjectColumn{ .Object = &Object });
			}
			if (FTypedElementClassTypeInfoColumn* ClassColumn = Storage->GetColumn<FTypedElementClassTypeInfoColumn>(Row))
			{
				ClassColumn->TypeInfo = Object.GetClass();
			}
			else
			{
				Storage->AddColumn(Row, FTypedElementClassTypeInfoColumn{ .TypeInfo = Object.GetClass() });
			}
			if (bClassDefaultObject)
			{
				Storage->AddColumn<FTypedElementClassDefaultObjectTag>(Row);
			}
			return Row;
		}

		RowHandle AddMappedObjectRow(UObject& Object)
		{
			const RowHandle Row = AddObjectRow(Object);
			if (Row == InvalidRowHandle)
			{
				return InvalidRowHandle;
			}
			const RowHandle Existing = Storage->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(&Object));
			if (Existing != InvalidRowHandle && Existing != Row && Storage->IsRowAvailable(Existing))
			{
				AddError(FString::Printf(TEXT("Synthetic object '%s' was already mapped to a live row."), *Object.GetName()));
				return InvalidRowHandle;
			}
			if (Existing != InvalidRowHandle && Existing != Row)
			{
				Storage->RemoveRowMapping(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(&Object));
			}
			Storage->MapRow(ICompatibilityProvider::ObjectMappingDomain, FMapKey(&Object), Row);
			TrackMapping(ICompatibilityProvider::ObjectMappingDomain, FMapKey(&Object));
			return Row;
		}

		UObject* GetClassDefaultObject(const FRegisteredClass& ClassInfo)
		{
			return ClassInfo.Class ? ClassInfo.Class->GetDefaultObject() : nullptr;
		}

		UBaseVerseSubobject* NewVerseSubobject(UObject& Outer, const FRegisteredClass& ClassInfo, FName Name)
		{
			if (ClassInfo.Class == nullptr)
			{
				return nullptr;
			}

			UObject* Object = NewObject<UObject>(&Outer, ClassInfo.Class, Name, RF_NoFlags);
			UBaseVerseSubobject* Subobject = Cast<UBaseVerseSubobject>(Object);
			if (!Subobject)
			{
				AddError(TEXT("Expected synthetic field value to derive from UBaseVerseSubobject."));
				return nullptr;
			}
			Subobject->AddToRoot();
			RootedObjects.Add(Subobject);
			return Subobject;
		}

		void CacheArchetype(UObject& Object, UObject& Archetype)
		{
			FEditorCacheArchetypeManager::Get().CacheArchetype(&Object, &Archetype);
			CachedArchetypeObjects.AddUnique(&Object);
		}

		void SetOwningAccess(UBaseVerseSubobject& Subobject, EVerseAccessLevel Access)
		{
			UE::AccessSpecifier::SetOwningFieldAccessSpecifier(&Subobject, FVerseAccessSpecifier(Access));
		}

		void SetWasAdded(UObject& Object, bool bWasAdded)
		{
			FOverriddenPropertySet* Overrides = FOverridableManager::Get().RestoreOverrideOperation(
				&Object,
				bWasAdded ? EOverriddenPropertyOperation::Add : EOverriddenPropertyOperation::None,
				/*bNeedsSubobjectTemplateInstantiation*/ false,
				/*bDontClearOverrides*/ true);
			TestNotNull(TEXT("Expected a declaration override record."), Overrides);
			if (Overrides)
			{
				Overrides->SetWasAdded(bWasAdded);
				TestEqual(TEXT("Expected declaration state to match the fixture."), Overrides->WasAdded(), bWasAdded);
				OverrideObjects.AddUnique(&Object);
			}
		}

		// Stages a component Field row when the value is a component, as production registration does.
		RowHandle AddFieldRow(RowHandle OwnerRow, RowHandle ValueRow = InvalidRowHandle)
		{
			const FTypedElementUObjectColumn* ValueColumn = ValueRow != InvalidRowHandle
				? Storage->GetColumn<FTypedElementUObjectColumn>(ValueRow)
				: nullptr;
			const bool bComponentField = ValueColumn != nullptr && Cast<verse::component>(ValueColumn->Object.Get()) != nullptr;
			return StageFieldRow(OwnerRow, ValueRow, bComponentField);
		}

		RowHandle AddComponentFieldRowWithoutValue(RowHandle OwnerRow)
		{
			bool bComponentField = true;
			return StageFieldRow(OwnerRow, InvalidRowHandle, bComponentField);
		}

		RowHandle StageFieldRow(RowHandle OwnerRow, RowHandle ValueRow, bool bComponentField)
		{
			const FName ValueName("SyntheticFieldValue");
			const RowHandle FieldRow = bComponentField
				? UE::EntityEditor::VerseFields::AddComponentFieldRowForTesting(*Storage, OwnerRow, ValueRow, ValueName)
				: UE::EntityEditor::VerseFields::AddEntityFieldRowForTesting(*Storage, OwnerRow, ValueRow, ValueName);
			if (FieldRow == InvalidRowHandle)
			{
				AddError(TEXT("Failed to stage a Verse field row; expected the field table, both field relations and any owner or value row to be available."));
				return InvalidRowHandle;
			}
			RowsToRemove.Add(FieldRow);
			TestTrue(TEXT("Field isn't a Verse path row."), GetVersePathName(*Storage, FieldRow).HasError());
			return FieldRow;
		}

		using EFieldVerb = UE::EntityEditor::VerseFields::EVerseFieldAccessVerb;

		TValueOrError<void, UE::UnifiedError::FError> TrySetFieldAccess(RowHandle FieldRow, EFieldVerb Verb, EVerseAccessLevel Access)
		{
			return UE::EntityEditor::VerseFields::SetFieldAccess(*Storage, FieldRow, Verb, Access);
		}

		TOptional<EVerseAccessLevel> FindAuthoredAccess(RowHandle FieldRow, EFieldVerb Verb)
		{
			return UE::EntityEditor::VerseFields::FindAuthoredFieldAccessForTesting(*Storage, FieldRow, Verb);
		}

		TValueOrError<void, UE::UnifiedError::FError> TryClearAuthoredAccess(RowHandle FieldRow, EFieldVerb Verb)
		{
			return UE::EntityEditor::VerseFields::SetAuthoredFieldAccessForTesting(*Storage, FieldRow, Verb, TOptional<EVerseAccessLevel>{});
		}

		void SetFieldReadAccess(RowHandle FieldRow, EVerseAccessLevel Access)
		{
			const TValueOrError<void, UE::UnifiedError::FError> Result = UE::EntityEditor::VerseFields::SetAuthoredFieldAccessForTesting(
				*Storage, FieldRow, UE::EntityEditor::VerseFields::EVerseFieldAccessVerb::Read, Access);
			if (Result.HasError())
			{
				AddError(Result.GetError().GetErrorMessage().ToString());
			}
		}

		bool HasAuthoredFieldReadAccess(RowHandle FieldRow)
		{
			return UE::EntityEditor::VerseFields::FindAuthoredFieldAccessForTesting(
				*Storage, FieldRow, UE::EntityEditor::VerseFields::EVerseFieldAccessVerb::Read).IsSet();
		}

		// Invalid for a non-field row too; tests that care about the error call the API directly.
		RowHandle GetFieldOwnerRow(RowHandle FieldRow)
		{
			const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> Result =
				UE::EntityEditor::VerseFields::GetFieldOwnerRow(*Storage, FieldRow);
			return Result.HasValue() ? RowHandle(Result.GetValue()) : InvalidRowHandle;
		}

		RowHandle GetFieldValueRow(RowHandle FieldRow)
		{
			const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> Result =
				UE::EntityEditor::VerseFields::GetFieldValueRow(*Storage, FieldRow);
			return Result.HasValue() ? RowHandle(Result.GetValue()) : InvalidRowHandle;
		}

		void ExpectRead(const TCHAR* Label, RowHandle ScopeRow, RowHandle TargetRow, EExpectedAccess Expected)
		{
			TestEqual(Label, ToExpectedAccess(Provider->CanRead(*Storage, ScopeRow, TargetRow)), Expected);
		}

		void ExpectConstruct(const TCHAR* Label, RowHandle ScopeRow, RowHandle TargetRow, EExpectedAccess Expected)
		{
			TestEqual(Label, ToExpectedAccess(Provider->CanConstruct(*Storage, ScopeRow, TargetRow)), Expected);
		}

		void ExpectInherit(const TCHAR* Label, RowHandle ScopeRow, RowHandle TargetRow, EExpectedAccess Expected)
		{
			TestEqual(Label, ToExpectedAccess(Provider->CanInherit(*Storage, ScopeRow, TargetRow)), Expected);
		}

		void ExpectNoVisibleType(const TCHAR* Label, const FVerseAccessResult& Result, EExpectedAccess Expected)
		{
			TestEqual(Label, ToExpectedAccess(Result), Expected);
			if (const FVerseAccessDecision* Decision = Result.TryGetValue())
			{
				TestEqual(TEXT("Expected VPR access result to have no visible TypeInfo row."), Decision->VisibleTypeRow, InvalidRowHandle);
				TestTrue(TEXT("Expected VPR access result to have no visible class."), Decision->VisibleClass == nullptr);
			}
		}

		void ExpectReadNoVisibleType(const TCHAR* Label, RowHandle ScopeRow, RowHandle TargetRow, EExpectedAccess Expected)
		{
			ExpectNoVisibleType(Label, Provider->CanRead(*Storage, ScopeRow, TargetRow), Expected);
		}

		void ExpectConstructNoVisibleType(const TCHAR* Label, RowHandle ScopeRow, RowHandle TargetRow, EExpectedAccess Expected)
		{
			ExpectNoVisibleType(Label, Provider->CanConstruct(*Storage, ScopeRow, TargetRow), Expected);
		}

		bool BuildCommonPathRows()
		{
			DomainPath = FString::Printf(TEXT("/accessprovidertests%s.com"), *RunId);
			ModuleAPath = MakeSyntheticPath(TEXT("module_a"));
			ModuleAChildPath = MakeSyntheticPath(TEXT("module_a/child"));
			ModuleBPath = MakeSyntheticPath(TEXT("module_b"));
			EpicDomainPath = MakeSyntheticPath(TEXT("epic"));
			EpicModulePath = MakeSyntheticPath(TEXT("epic/module"));

			DomainRow = AddDomainRow(DomainPath);
			ModuleARow = AddModuleRow(ModuleAPath, DomainRow);
			ModuleAChildRow = AddModuleRow(ModuleAChildPath, ModuleARow);
			ModuleBRow = AddModuleRow(ModuleBPath, DomainRow);
			EpicDomainRow = AddDomainRow(EpicDomainPath, true);
			EpicModuleRow = AddModuleRow(EpicModulePath, EpicDomainRow);

			TestEqual(TEXT("Expected normalized ModuleA path to resolve the synthetic module row."),
				LookupPathRow(NormalizeVersePathForLookup(ModuleAPath)),
				ModuleARow);
			TestEqual(TEXT("Expected normalized ModuleB path to resolve the synthetic module row."),
				LookupPathRow(NormalizeVersePathForLookup(ModuleBPath)),
				ModuleBRow);

			return DomainRow != InvalidRowHandle
				&& ModuleARow != InvalidRowHandle
				&& ModuleAChildRow != InvalidRowHandle
				&& ModuleBRow != InvalidRowHandle
				&& EpicDomainRow != InvalidRowHandle
				&& EpicModuleRow != InvalidRowHandle;
		}

		bool RegisterCoreClasses(
			FRegisteredClass& OutBase,
			FRegisteredClass& OutDerived,
			FRegisteredClass& OutUnrelated,
			FRegisteredClass& OutValueType)
		{
			UEntityPrefab* BasePrefab = CreateTestPrefab(TEXT("AccessBase"));
			UEntityPrefab* DerivedPrefab = BasePrefab && BasePrefab->GeneratedClass
				? CreateTestPrefab(TEXT("AccessDerived"), BasePrefab->GeneratedClass.Get())
				: nullptr;
			UEntityPrefab* UnrelatedPrefab = CreateTestPrefab(TEXT("AccessUnrelated"));
			UEntityPrefab* ValuePrefab = CreateTestPrefab(TEXT("AccessValue"));
			if (!BasePrefab || !DerivedPrefab || !UnrelatedPrefab || !ValuePrefab)
			{
				return false;
			}

			OutBase = RegisterClassInModule(*BasePrefab, ModuleARow);
			OutDerived = RegisterClassInModule(*DerivedPrefab, ModuleBRow);
			OutUnrelated = RegisterClassInModule(*UnrelatedPrefab, ModuleBRow);
			OutValueType = RegisterClassInModule(*ValuePrefab, ModuleARow);
			RegisterSubclass(OutDerived, OutBase);
			OutValueType.TypeRow = RegisterTypeForClass(OutValueType);
			return OutBase.VerseRow != InvalidRowHandle
				&& OutDerived.VerseRow != InvalidRowHandle
				&& OutUnrelated.VerseRow != InvalidRowHandle
				&& OutValueType.VerseRow != InvalidRowHandle
				&& OutValueType.TypeRow != InvalidRowHandle;
		}

		RowHandle AddCdoObjectRow(const FRegisteredClass& ClassInfo)
		{
			UObject* CDO = GetClassDefaultObject(ClassInfo);
			return CDO ? AddObjectRow(*CDO, true) : InvalidRowHandle;
		}

		RowHandle AddFieldWithValue(RowHandle OwnerRow, UObject& OwnerObject, const FRegisteredClass& ValueType, FName ValueName, UBaseVerseSubobject** OutValue = nullptr)
		{
			UBaseVerseSubobject* Value = NewVerseSubobject(OwnerObject, ValueType, ValueName);
			if (OutValue)
			{
				*OutValue = Value;
			}
			if (!Value)
			{
				return InvalidRowHandle;
			}

			SetWasAdded(*Value, true);
			const RowHandle ValueRow = AddObjectRow(*Value);
			const RowHandle FieldRow = AddFieldRow(OwnerRow, ValueRow);
			TestTrue(TEXT("Fresh field value establishes a local declaration."), UE::EntityEditor::VerseFields::IsFieldDeclaredHere(*Storage, FieldRow));
			return FieldRow;
		}

		RowHandle AddRegisteredDeclarationField(
			const FRegisteredClass& DeclaringClass,
			const FRegisteredClass& ValueType,
			EVerseAccessLevel Access,
			FName ValueName,
			UBaseVerseSubobject** OutValue = nullptr)
		{
			UObject* DeclaringCDO = GetClassDefaultObject(DeclaringClass);
			const RowHandle DeclaringOwnerRow = AddCdoObjectRow(DeclaringClass);
			if (!DeclaringCDO || DeclaringOwnerRow == InvalidRowHandle)
			{
				return InvalidRowHandle;
			}

			UBaseVerseSubobject* DeclaredValue = NewVerseSubobject(*DeclaringCDO, ValueType, ValueName);
			if (OutValue)
			{
				*OutValue = DeclaredValue;
			}
			if (!DeclaredValue)
			{
				return InvalidRowHandle;
			}
			SetOwningAccess(*DeclaredValue, Access);
			SetWasAdded(*DeclaredValue, true);

			const RowHandle DeclaredValueRow = AddMappedObjectRow(*DeclaredValue);
			const RowHandle DeclaredFieldRow = AddFieldRow(DeclaringOwnerRow, DeclaredValueRow);
			SetFieldReadAccess(DeclaredFieldRow, Access);
			return DeclaredFieldRow;
		}

		RowHandle AddInheritedFieldInstance(
			const FRegisteredClass& InstanceOwnerClass,
			const FRegisteredClass& ArchetypeOwnerClass,
			const FRegisteredClass& ValueType,
			FName ValueName,
			UBaseVerseSubobject** OutValue = nullptr)
		{
			UObject* InstanceOwner = GetClassDefaultObject(InstanceOwnerClass);
			UObject* ArchetypeOwner = GetClassDefaultObject(ArchetypeOwnerClass);
			const RowHandle InstanceOwnerRow = AddCdoObjectRow(InstanceOwnerClass);
			if (!InstanceOwner || !ArchetypeOwner || InstanceOwnerRow == InvalidRowHandle)
			{
				return InvalidRowHandle;
			}

			UBaseVerseSubobject* Value = NewVerseSubobject(*InstanceOwner, ValueType, ValueName);
			if (OutValue)
			{
				*OutValue = Value;
			}
			if (!Value)
			{
				return InvalidRowHandle;
			}
			UObject* Archetype = FindObject<UObject>(ArchetypeOwner, *ValueName.ToString());
			if (!Archetype)
			{
				AddError(TEXT("Expected synthetic archetype object to exist."));
				return InvalidRowHandle;
			}
			CacheArchetype(*Value, *Archetype);
			SetWasAdded(*Value, false);
			TestEqual(TEXT("Expected synthetic field value to use the requested archetype."), Value->GetArchetype(), Archetype);

			const RowHandle ValueRow = AddObjectRow(*Value);
			return AddFieldRow(InstanceOwnerRow, ValueRow);
		}

		UWorld* CreateOtherWorld()
		{
			const FString WorldName = FString::Printf(TEXT("VerseAccessOtherWorld%s"), *RunId);
			UPackage* Package = CreatePackage(*FString::Printf(TEXT("/SceneGraphTests/PeerLevel%s/%s"), *RunId, *WorldName));
			OtherWorld = UWorld::CreateWorld(EWorldType::Editor, false, FName(WorldName), Package);
			Package->SetFlags(RF_Transient | RF_Public);
			Package->AddToRoot();
			FWorldContext& WorldContext = GEngine->CreateNewWorldContext(OtherWorld->WorldType);
			WorldContext.SetCurrentWorld(OtherWorld);
			OtherWorld->InitializeActorsForPlay(FURL());
			OtherWorld->BeginPlay();
			return OtherWorld;
		}

		verse::entity* CreateNestedLevelParent(int32 NestingDepth = 3, UWorld* World = nullptr)
		{
			if (World == nullptr)
			{
				World = TestContext->TestWorld;
			}
			verse::entity* Parent = nullptr;
			if (!TestTrue(TEXT("NestingDepth must be positive."), NestingDepth > 0))
			{
				return nullptr;
			}
			for (int32 Depth = 0; Depth < NestingDepth; ++Depth)
			{
				Parent = UE::SceneGraphUtil::CreateEntity(
					UE::SceneGraphUtil::FCreateEntityParams(World).SetParentEntity(Parent));
				if (!TestNotNull(TEXT("Level grouping entity was created."), Parent))
				{
					return nullptr;
				}
				if (Parent == nullptr)
				{
					return nullptr; // Appease static analysis
				}
				if (NestingDepth > 3 && !TestTrue(TEXT("Deep fixture names stay below the FName path limit."),
					Parent->Rename(TEXT("N"), nullptr, REN_DontCreateRedirectors | REN_NonTransactional)))
				{
					return nullptr;
				}
			}
			if (Parent == nullptr || World == nullptr)
			{
				return nullptr; // Appease static analysis
			}
			TestEqual(TEXT("Grouping entities belong to the test level."), Parent->GetLevel(), World->PersistentLevel.Get());
			TestNotNull(TEXT("Grouping entities belong to an ALevelEntity."), ALevelEntity::GetLevelEntityActor(Parent));
			return Parent;
		}

		RowHandle RegisterWorldField(UObject& Owner, UBaseVerseSubobject& Value, RowHandle* OutValueRow = nullptr)
		{
			const RowHandle OwnerRow = AddObjectRow(Owner);
			const RowHandle ValueRow = AddObjectRow(Value);
			if (OutValueRow != nullptr)
			{
				*OutValueRow = ValueRow;
			}
			const RowHandle FieldRow = Cast<verse::component>(&Value) != nullptr
				? UE::EntityEditor::VerseFields::FindOrCreateComponentFieldRow(
					*Storage, OwnerRow, ValueRow, Value.GetClass(), Value.GetFName())
				: UE::EntityEditor::VerseFields::FindOrCreateEntityFieldRow(
					*Storage, OwnerRow, ValueRow, Value.GetClass(), Value.GetFName());
			TestTrue(TEXT("Production field registration succeeds."), Storage->IsRowAssigned(FieldRow));
			if (FieldRow != InvalidRowHandle)
			{
				RowsToRemove.AddUnique(FieldRow);
			}
			return FieldRow;
		}

		// Replaces the type row's superclass edge and keeps its interface edges, so a test can detach a type from its real base or attach it to a fake one.
		void SetSuperClassRow(RowHandle TypeRow, RowHandle SuperClassRow)
		{
			TArray<RowHandle> BaseRows;
			Storage->GetRelationObjects(TypeInheritsFromRelation, TypeRow, BaseRows);
			for (RowHandle BaseRow : BaseRows)
			{
				if (!Storage->HasColumns<FTypeInfoInterfaceTag>(BaseRow))
				{
					Storage->DestroyRelation(TypeInheritsFromRelation, TypeRow, BaseRow);
				}
			}
			if (SuperClassRow != InvalidRowHandle)
			{
				Storage->CreateRelation(TypeInheritsFromRelation, TypeRow, SuperClassRow);
			}
		}

	END_DEFINE_SPEC(FVerseAccessProviderTestFixture)

	void FVerseAccessProviderTestFixture::Define()
	{
		BeforeEach([this]()
		{
			bReady = false;
			if (!FPackageName::MountPointExists(TEXT("/SceneGraphTests/")))
			{
				FPackageName::RegisterMountPoint(TEXT("/SceneGraphTests/"), TestMountContentDir());
				bRegisteredTestMountPoint = true;
			}

			RunId = FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(12).ToLower();
			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor);
			Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			Compatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
			Provider = GetVerseAccessSpecifierProvider();

			TestNotNull(TEXT("Expected TEDS to be available."), Storage);
			TestNotNull(TEXT("Expected TEDS compatibility to be available."), Compatibility);
			TestNotNull(TEXT("Expected Verse access provider to be available."), Provider);
			if (!Storage || !Compatibility || !Provider)
			{
				return;
			}

			TypeInheritsFromRelation = Storage->FindRelationType(TypeInfo::TypeInheritsFromRelationName);

			// Staging a row fails unless the field table and both field relations are registered.
			const RowHandle ProbeRow = UE::EntityEditor::VerseFields::AddEntityFieldRowForTesting(
				*Storage, InvalidRowHandle, InvalidRowHandle, FName("ReadinessProbe"));
			const bool bFieldRowsAvailable = ProbeRow != InvalidRowHandle;
			if (bFieldRowsAvailable)
			{
				Storage->RemoveRow(ProbeRow);
			}

			TestTrue(TEXT("Expected the Verse field table and both field relations."), bFieldRowsAvailable);
			TestTrue(TEXT("Expected TypeInheritsFrom relation."), TypeInheritsFromRelation != InvalidRelationTypeHandle);

			const bool bRequiredHandlesReady =
				bFieldRowsAvailable
				&& TypeInheritsFromRelation != InvalidRelationTypeHandle;
			if (!bRequiredHandlesReady)
			{
				return;
			}

			SharedPathSnapshot = SnapshotSharedRootRows();
			bReady = BuildCommonPathRows();
		});

		AfterEach([this]()
		{
			for (UObject* Object : CachedArchetypeObjects)
			{
				if (Object)
				{
					FEditorCacheArchetypeManager::Get().ResetCacheArchetype(Object);
				}
			}
			CachedArchetypeObjects.Empty();

			for (UObject* Object : OverrideObjects)
			{
				if (Object)
				{
					FOverridableManager::Get().Disable(Object, /*bPropagateToSubObjects*/ false);
				}
			}
			OverrideObjects.Empty();

			if (Storage)
			{
				for (const RowHandle ScopeRow : ScopeRowsToRemove)
				{
					Storage->RemoveScopeRow(ScopeRow);
					TestFalse(TEXT("Expected test editing scope to be removed."), Storage->IsRowAvailable(ScopeRow));
				}
				for (const FMappedKey& Mapping : MappingsToRemove)
				{
					Storage->RemoveRowMapping(Mapping.Domain, FMapKeyView(Mapping.Key));
					TestEqual(TEXT("Expected synthetic row mapping to be removed."), Storage->LookupMappedRow(Mapping.Domain, FMapKeyView(Mapping.Key)), InvalidRowHandle);
				}
				for (const FString& Path : VersePathsToUnmap)
				{
					RemoveVersePathRowMappingForTesting(*Storage, Path);
					TestEqual(TEXT("Expected synthetic Verse path mapping to be removed."), LookupPathRow(Path), InvalidRowHandle);
				}

				for (int32 Index = RowsToRemove.Num() - 1; Index >= 0; --Index)
				{
					const RowHandle Row = RowsToRemove[Index];
					if (Row != InvalidRowHandle && Storage->IsRowAvailable(Row))
					{
						Storage->RemoveRow(Row);
					}
					if (Row != InvalidRowHandle)
					{
						TestFalse(TEXT("Expected synthetic row to be removed."), Storage->IsRowAvailable(Row));
					}
				}
			}

			for (int32 Index = RootedObjects.Num() - 1; Index >= 0; --Index)
			{
				if (RootedObjects[Index] && RootedObjects[Index]->IsRooted())
				{
					RootedObjects[Index]->RemoveFromRoot();
				}
			}
			RootedObjects.Empty();

			if (OtherWorld)
			{
				UPackage* Package = OtherWorld->GetPackage();
				OtherWorld->RemoveFromRoot();
				OtherWorld->DestroyWorld(false);
				GEngine->DestroyWorldContext(OtherWorld);
				OtherWorld->MarkAsGarbage();
				Package->RemoveFromRoot();
				Package->MarkAsGarbage();
				OtherWorld = nullptr;
			}
			TestContext.Reset();
			ObjectTools::ForceDeleteObjects(Assets, false);
			Assets.Empty();

			if (Storage)
			{
				for (const FMappedKey& Mapping : MappingsToRemove)
				{
					TestEqual(TEXT("Expected synthetic row mapping to stay removed after asset deletion."), Storage->LookupMappedRow(Mapping.Domain, FMapKeyView(Mapping.Key)), InvalidRowHandle);
				}
				for (const RowHandle Row : RowsToRemove)
				{
					if (Row != InvalidRowHandle)
					{
						TestFalse(TEXT("Expected synthetic row to stay removed after asset deletion."), Storage->IsRowAvailable(Row));
					}
				}
				for (const FPathRowSnapshotEntry& Entry : SharedPathSnapshot)
				{
					TestEqual(
						TEXT("Expected shared Verse path mapping to remain unchanged."),
						LookupPathRow(Entry.Path),
						Entry.BeforeRow);
				}
				for (const FSharedClassMapping& Mapping : SharedClassMappings)
				{
					TestEqual(TEXT("Shared native class Verse mapping is preserved."),
						LookupPathRow(Mapping.Path), Mapping.VerseRow);
					TestEqual(TEXT("Shared native class TypeInfo mapping is preserved."),
						Storage->LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKeyView(Mapping.Class)), Mapping.TypeRow);
					if (Mapping.VerseRow != InvalidRowHandle)
					{
						TestTrue(TEXT("Shared native class Verse row remains available."), Storage->IsRowAvailable(Mapping.VerseRow));
					}
					if (Mapping.TypeRow != InvalidRowHandle)
					{
						TestTrue(TEXT("Shared native class TypeInfo row remains available."), Storage->IsRowAvailable(Mapping.TypeRow));
					}
				}
			}
			MappingsToRemove.Empty();
			VersePathsToUnmap.Empty();
			RowsToRemove.Empty();
			ScopeRowsToRemove.Empty();
			SharedPathSnapshot.Empty();
			SharedClassMappings.Empty();

			if (bRegisteredTestMountPoint)
			{
				FPackageName::UnRegisterMountPoint(TEXT("/SceneGraphTests/"), TestMountContentDir());
				bRegisteredTestMountPoint = false;
			}
		});

		It("AllowsPublicFieldWhenDeclarationCannotBeResolved", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const RowHandle FieldRow = AddFieldRow(InvalidRowHandle);
			ExpectRead(TEXT("Public fallback for unresolved field declaration"), ModuleARow, FieldRow, EExpectedAccess::Allowed);
		});

		It("MapsUnmappedClassOnPackageReload", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			UEntityPrefab* OldPrefab = CreateTestPrefab(TEXT("ReloadOld"));
			if (!OldPrefab)
			{
				return;
			}

			// The editor's class filter rejects test prefab classes, so the reloaded class is a native one whose mapping is lifted here.
			UClass* NewClass = verse::entity::StaticClass();
			const RowHandle NewClassRow = Storage->LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKeyView(NewClass));
			if (!Storage->IsRowAssigned(NewClassRow))
			{
				AddInfo(TEXT("Skipped: no type row for verse::entity."));
				return;
			}
			Storage->RemoveRowMapping(TypeInfo::TypeMappingDomain, FMapKeyView(NewClass));
			ON_SCOPE_EXIT
			{
				if (!Storage->IsRowAvailable(Storage->LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKeyView(NewClass))))
				{
					Storage->MapRow(TypeInfo::TypeMappingDomain, FMapKey(NewClass), NewClassRow);
				}
			};

			// The class maps to itself, as the event reads once references are fixed up: with a generated class as the old object,
			// the editor's own listener would reinstance it.
			TMap<UObject*, UObject*> RepointedObjects;
			RepointedObjects.Add(NewClass, NewClass);
			FPackageReloadedEvent ReloadEvent(OldPrefab->GetPackage(), OldPrefab->GetPackage(), MoveTemp(RepointedObjects));
			FCoreUObjectDelegates::OnPackageReloaded.Broadcast(EPackageReloadPhase::OnPackageFixup, &ReloadEvent);

			TestEqual(TEXT("A class that a package reload brings in is mapped to its type row."),
				Storage->LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKeyView(NewClass)), NewClassRow);
		});

		It("AllowsExplicitPublicFieldWhenOwnerCannotBeResolved", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const RowHandle FieldRow = AddFieldRow(InvalidRowHandle);
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Public);

			ExpectRead(TEXT("Explicit public field with unresolved owner remains visible"), ModuleARow, FieldRow, EExpectedAccess::Allowed);
		});

		It("ReturnsExplicitFieldLevelWithoutResolvingOwner", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const RowHandle FieldRow = AddFieldRow(InvalidRowHandle);
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Internal);

			const TOptional<EVerseAccessLevel> Level = Provider->GetFieldAccessLevel(*Storage, FieldRow, EVerseAccessVerb::Read);
			TestTrue(TEXT("Expected explicit field level to be available."), Level.IsSet());
			if (Level.IsSet())
			{
				TestEqual(TEXT("Expected field level to come from the explicit column."), Level.GetValue(), EVerseAccessLevel::Internal);
			}
			ExpectRead(TEXT("Restricted explicit field without owner is hidden"), ModuleARow, FieldRow, EExpectedAccess::NotAllowed);
		});

		It("ResolvesInternalFieldFromRegisteredDeclaringOwner", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle FieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("RegisteredInternal"));
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Internal);

			ExpectRead(TEXT("Internal field allows declaring module"), Base.VerseRow, FieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Internal field allows child module"), ModuleAChildRow, FieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Internal field denies sibling module"), Derived.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
		});

		It("TreatsRowsUnderTheVersePathRootAsTopLevel", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const RowHandle RootRow = GetVersePathRootRow(*Storage).GetValueOr(FTedsRowHandle{});
			TestTrue(TEXT("Expected the Verse path root to be registered."), RootRow != InvalidRowHandle);
			if (RootRow == InvalidRowHandle)
			{
				return;
			}

			// Its own domain, since the fixture has already mapped the synthetic one
			const FString RootDomainPath = FString::Printf(TEXT("/accessprovidertestsroot%s.com"), *RunId);
			const FString ModulePath = RootDomainPath + TEXT("/UnderRoot");
			const RowHandle RootDomainRow = AddPathRow(EVersePathKind::Domain, RootDomainPath, RootRow);
			const RowHandle ModuleRow = AddPathRow(EVersePathKind::Module, ModulePath, RootDomainRow);
			TestEqual(TEXT("Paths leave out the root."), GetVersePathStringForRow(*Storage, ModuleRow).GetValueOr(FString()), ModulePath);

			// Domain rows have no access of their own, so the default is checked as the domain encloses a Public module
			SetPathReadAccess(ModuleRow, EVerseAccessLevel::Public);
			ExpectRead(TEXT("A row under the root defaults to Public"), RootRow, ModuleRow, EExpectedAccess::Allowed);

			// Domains the registry synced are put under the root as their rows are made
			const RowHandle VerseOrgRow = LookupPathRow(TEXT("/verse.org"));
			if (Storage->IsRowAvailable(VerseOrgRow))
			{
				TestEqual(TEXT("A synced domain sits under the root."),
					GetVersePathParentRow(*Storage, VerseOrgRow).GetValueOr(FTedsRowHandle{}), RootRow);
			}
		});

		It("ResolvesVersePathRootAsOutsiderThatSeesOnlyPublic", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const RowHandle RootRow = GetVersePathRootRow(*Storage).GetValueOr(FTedsRowHandle{});
			TestTrue(TEXT("Expected the Verse path root to be registered."), RootRow != InvalidRowHandle);
			if (RootRow == InvalidRowHandle)
			{
				return;
			}
			const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> RootParent = GetVersePathParentRow(*Storage, RootRow);
			TestTrue(TEXT("Expected the Verse path root to have no parent."), RootParent.HasValue() && RootParent.GetValue() == InvalidRowHandle);
			TestEqual(TEXT("Expected the Verse path root's path to map back to it."),
				LookupPathRow(GetVersePathStringForRow(*Storage, RootRow).GetValueOr(FString())), RootRow);

			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			// Fields are only reachable through readable enclosing definitions, and a nested module defaults to Internal
			SetPathReadAccess(ModuleARow, EVerseAccessLevel::Public);

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle InternalFieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("ExternalInternal"));
			SetFieldReadAccess(InternalFieldRow, EVerseAccessLevel::Internal);
			const RowHandle PublicFieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("ExternalPublic"));
			SetFieldReadAccess(PublicFieldRow, EVerseAccessLevel::Public);

			const RowHandle ScopedFieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("ExternalScoped"));
			SetFieldReadAccess(ScopedFieldRow, EVerseAccessLevel::Scoped);
			const RowHandle PrivateFieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("ExternalPrivate"));
			SetFieldReadAccess(PrivateFieldRow, EVerseAccessLevel::Private);
			const RowHandle ProtectedFieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("ExternalProtected"));
			SetFieldReadAccess(ProtectedFieldRow, EVerseAccessLevel::Protected);
			const RowHandle EpicInternalFieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("ExternalEpicInternal"));
			SetFieldReadAccess(EpicInternalFieldRow, EVerseAccessLevel::EpicInternal);

			ExpectRead(TEXT("The root denies an Internal field"), RootRow, InternalFieldRow, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("The root denies a Scoped field"), RootRow, ScopedFieldRow, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("The root denies a Private field"), RootRow, PrivateFieldRow, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("The root denies a Protected field"), RootRow, ProtectedFieldRow, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("The root denies an EpicInternal field"), RootRow, EpicInternalFieldRow, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("The root allows a Public field"), RootRow, PublicFieldRow, EExpectedAccess::Allowed);
		});

		It("ResolvesScopedFieldAsInternalFromRegisteredDeclaringOwner", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle FieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("RegisteredScoped"));
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Scoped);

			// ValueType shares Base's module but is not the declaring class, so the declaring-class early-out can't hide the result.
			ExpectRead(TEXT("Scoped field allows another class in the declaring module"), ValueType.VerseRow, FieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Scoped field allows child module"), ModuleAChildRow, FieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Scoped field denies sibling module"), Derived.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
		});

		It("ResolvesComponentFieldWithRestrictedOwnerAndNoValue", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle FieldRow = AddComponentFieldRowWithoutValue(BaseOwnerRow);
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Internal);

			ExpectRead(TEXT("Component field without value allows declaring module"), Base.VerseRow, FieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Component field without value denies sibling module"), Derived.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
		});

		It("ResolvesPrivateFieldFromRegisteredDeclaringOwner", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle FieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("RegisteredPrivate"));
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Private);

			ExpectRead(TEXT("Private field allows declaring class"), Base.VerseRow, FieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Private field denies subclass"), Derived.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("Private field denies unrelated class"), Unrelated.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
		});

		It("ResolvesProtectedFieldFromRegisteredDeclaringOwner", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle FieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("RegisteredProtected"));
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Protected);

			ExpectRead(TEXT("Protected field allows declaring class"), Base.VerseRow, FieldRow, EExpectedAccess::Allowed);
			// Derived sits in a different module than Base, so only the subclass edge can grant this.
			ExpectRead(TEXT("Protected field allows subclass"), Derived.VerseRow, FieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Protected field denies unrelated class"), Unrelated.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("Protected field denies another class in the declaring module"),
				ValueType.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("Protected field denies the declaring module itself"), ModuleARow, FieldRow, EExpectedAccess::NotAllowed);
			TestTrue(TEXT("A protected field read with no scope is a ScopeUnresolved error."),
				IsError(Provider->CanRead(*Storage, InvalidRowHandle, FieldRow), EVerseAccessError::ScopeUnresolved));
		});

		It("ResolvesProtectedFieldFromGrandchildInItsOwnModule", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const RowHandle ModuleCRow = AddModuleRow(MakeSyntheticPath(TEXT("module_c")), DomainRow);
			UEntityPrefab* GrandchildPrefab = CreateTestPrefab(TEXT("AccessGrandchild"), Derived.Class);
			UEntityPrefab* NeighborPrefab = CreateTestPrefab(TEXT("AccessGrandchildNeighbor"));
			if (!GrandchildPrefab || !NeighborPrefab)
			{
				return;
			}
			const FRegisteredClass Grandchild = RegisterClassInModule(*GrandchildPrefab, ModuleCRow);
			const FRegisteredClass Neighbor = RegisterClassInModule(*NeighborPrefab, ModuleCRow);
			RegisterSubclass(Grandchild, Derived);

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle FieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("GrandchildProtected"));
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Protected);

			// Grandchild only reaches Base through Derived, in a module that is neither Base's nor Derived's.
			ExpectRead(TEXT("Protected field allows a grandchild in its own module"), Grandchild.VerseRow, FieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Protected field denies an unrelated class in the grandchild's module"),
				Neighbor.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("Protected field denies the grandchild's module"), ModuleCRow, FieldRow, EExpectedAccess::NotAllowed);
		});

		It("ResolvesFieldAccessFromScopesNestedInAClass", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle ProtectedFieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("NestedScopeProtected"));
			SetFieldReadAccess(ProtectedFieldRow, EVerseAccessLevel::Protected);
			const RowHandle PrivateFieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("NestedScopePrivate"));
			SetFieldReadAccess(PrivateFieldRow, EVerseAccessLevel::Private);

			const RowHandle BaseFunctionRow = AddPathRow(EVersePathKind::Function, Base.Path + TEXT("/ReadsOwnFields"), Base.VerseRow);
			const RowHandle DerivedFunctionRow = AddPathRow(EVersePathKind::Function, Derived.Path + TEXT("/ReadsInheritedFields"), Derived.VerseRow);
			const RowHandle UnrelatedFunctionRow =
				AddPathRow(EVersePathKind::Function, Unrelated.Path + TEXT("/ReadsOtherFields"), Unrelated.VerseRow);

			// Each function reads with the access of the class it is declared in.
			ExpectRead(TEXT("A function in the declaring class reads its private field"),
				BaseFunctionRow, PrivateFieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("A function in the declaring class reads its protected field"),
				BaseFunctionRow, ProtectedFieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("A function in a subclass reads a protected field"), DerivedFunctionRow, ProtectedFieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("A function in a subclass can't read a private field"), DerivedFunctionRow, PrivateFieldRow, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("A function in an unrelated class can't read a protected field"),
				UnrelatedFunctionRow, ProtectedFieldRow, EExpectedAccess::NotAllowed);
		});

		It("UsesRegisteredArchetypeDeclarationForInheritedField", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UBaseVerseSubobject* DeclaredValue = nullptr;
			AddRegisteredDeclarationField(Base, ValueType, EVerseAccessLevel::Internal, FName("InheritedRegistered"), &DeclaredValue);
			const RowHandle InstanceFieldRow = AddInheritedFieldInstance(Derived, Base, ValueType, FName("InheritedRegistered"));
			TestNotNull(TEXT("Expected registered declaration value."), DeclaredValue);

			ExpectRead(TEXT("Inherited registered field allows declaring module"), Base.VerseRow, InstanceFieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Inherited registered field denies instance module"), Derived.VerseRow, InstanceFieldRow, EExpectedAccess::NotAllowed);
		});

		It("UsesRegisteredArchetypeDeclarationForInheritedProtectedField", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UBaseVerseSubobject* DeclaredValue = nullptr;
			AddRegisteredDeclarationField(Base, ValueType, EVerseAccessLevel::Protected, FName("InheritedProtected"), &DeclaredValue);
			const RowHandle InstanceFieldRow = AddInheritedFieldInstance(Derived, Base, ValueType, FName("InheritedProtected"));
			TestNotNull(TEXT("Expected registered declaration value."), DeclaredValue);

			const TOptional<EVerseAccessLevel> Access = Provider->GetFieldAccessLevel(*Storage, InstanceFieldRow, EVerseAccessVerb::Read);
			TestTrue(TEXT("Inherited field resolves the declaration's Protected level."),
				Access.IsSet() && Access.GetValue() == EVerseAccessLevel::Protected);
			ExpectRead(TEXT("Inherited protected field allows declaring class"), Base.VerseRow, InstanceFieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Inherited protected field allows the inheriting subclass"),
				Derived.VerseRow, InstanceFieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Inherited protected field denies unrelated class"), Unrelated.VerseRow, InstanceFieldRow, EExpectedAccess::NotAllowed);
		});

		It("ShowsInheritedProtectedFieldWhileEditingDerivedPrefab", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			UEntityPrefab* BasePrefab = CreateTestPrefab(TEXT("EditedProtectedBase"));
			UEntityPrefab* DerivedPrefab = BasePrefab && BasePrefab->GeneratedClass
				? CreateTestPrefab(TEXT("EditedProtectedDerived"), BasePrefab->GeneratedClass.Get())
				: nullptr;
			UEntityPrefab* UnrelatedPrefab = CreateTestPrefab(TEXT("EditedProtectedUnrelated"));
			UEntityPrefab* ValuePrefab = CreateTestPrefab(TEXT("EditedProtectedValue"));
			if (!BasePrefab || !DerivedPrefab || !UnrelatedPrefab || !ValuePrefab)
			{
				return;
			}

			const FRegisteredClass Base = RegisterClassInModule(*BasePrefab, ModuleARow);
			const FRegisteredClass Derived = RegisterClassInModule(*DerivedPrefab, ModuleBRow);
			const FRegisteredClass Unrelated = RegisterClassInModule(*UnrelatedPrefab, ModuleBRow);
			FRegisteredClass ValueType = RegisterClassInModule(*ValuePrefab, ModuleARow);
			ValueType.TypeRow = RegisterTypeForClass(ValueType);
			// No RegisterSubclass here: the link has to come from creating the derived prefab.
			if (!TestTrue(TEXT("Creating the derived prefab links its class row to the base's."),
				IsVersePathSubClassForTesting(*Storage, Derived.VerseRow, Base.VerseRow)))
			{
				return;
			}

			AddRegisteredDeclarationField(Base, ValueType, EVerseAccessLevel::Protected, FName("EditedProtected"));
			const RowHandle InstanceFieldRow = AddInheritedFieldInstance(Derived, Base, ValueType, FName("EditedProtected"));

			const RowHandle DerivedScopeVerseRow =
				UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, AddEditingScope(Derived.Path, AddCdoObjectRow(Derived)));
			const RowHandle UnrelatedScopeVerseRow =
				UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, AddEditingScope(Unrelated.Path, AddCdoObjectRow(Unrelated)));
			TestEqual(TEXT("Editing the derived prefab resolves to its class row."), DerivedScopeVerseRow, Derived.VerseRow);
			TestEqual(TEXT("Editing the unrelated prefab resolves to its class row."), UnrelatedScopeVerseRow, Unrelated.VerseRow);

			ExpectRead(TEXT("Editing the derived prefab shows the inherited protected field"),
				DerivedScopeVerseRow, InstanceFieldRow, EExpectedAccess::Allowed);
			TestTrue(TEXT("Editing an unrelated prefab hides the protected field with an AccessLevel denial."),
				IsDenied(Provider->CanRead(*Storage, UnrelatedScopeVerseRow, InstanceFieldRow), EVerseAccessDenial::AccessLevel));
		});

		It("UsesSerializedDeclaringScopeForNestedRegisteredField", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			UEntityPrefab* NestedOwnerPrefab = CreateTestPrefab(TEXT("NestedOwnerType"));
			if (!NestedOwnerPrefab)
			{
				return;
			}
			FRegisteredClass NestedOwnerType = RegisterClassInModule(*NestedOwnerPrefab, ModuleBRow);
			NestedOwnerType.TypeRow = RegisterTypeForClass(NestedOwnerType);
			UBaseVerseSubobject* IntermediateOwner = NewVerseSubobject(*GetClassDefaultObject(Base), NestedOwnerType, FName("IntermediateOwner"));
			if (!IntermediateOwner)
			{
				return;
			}
			const RowHandle IntermediateOwnerRow = AddObjectRow(*IntermediateOwner);
			AddFieldRow(BaseOwnerRow, IntermediateOwnerRow);
			UBaseVerseSubobject* NestedOwner = NewVerseSubobject(*IntermediateOwner, NestedOwnerType, FName("NestedOwner"));
			if (!NestedOwner)
			{
				return;
			}
			const RowHandle NestedOwnerRow = AddObjectRow(*NestedOwner);
			AddFieldRow(IntermediateOwnerRow, NestedOwnerRow);
			const RowHandle FieldRow = AddFieldWithValue(NestedOwnerRow, *NestedOwner, ValueType, FName("NestedOwnedField"));
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Private);

			TestEqual(TEXT("Field retains its direct declaring owner."), GetFieldOwnerRow(FieldRow), NestedOwnerRow);
			ExpectRead(TEXT("Declaring class reads a private field on its nested object"), Base.VerseRow, FieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Nested object's class is not the declaring class"), NestedOwnerType.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("Subclass does not declare an inherited private field"), Derived.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("Same-module class does not declare the field"), ValueType.VerseRow, FieldRow, EExpectedAccess::NotAllowed);

		});

		It("DeniesRestrictedFieldWithDetachedDeclaringOwner", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UBaseVerseSubobject* OwnerWithoutCDO = NewVerseSubobject(*GetTransientPackage(), Base, FName("OwnerWithoutCDO"));
			if (!OwnerWithoutCDO)
			{
				return;
			}
			const RowHandle OwnerRow = AddObjectRow(*OwnerWithoutCDO);
			const RowHandle FieldRow = AddFieldRow(OwnerRow);
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Internal);

			ExpectRead(TEXT("Detached owner does not establish its object's class as declaring class"), Base.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("Internal field denies sibling module"), Derived.VerseRow, FieldRow, EExpectedAccess::NotAllowed);

			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Private);
			ExpectRead(TEXT("Private field requires a validated declaring definition"), Base.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("Private field denies subclass"), Derived.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
		});


		It("DeniesRegisteredInheritedFieldWhenDeclaringClassPathIsUnmapped", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const RowHandle DeclaredFieldRow = AddRegisteredDeclarationField(
				Base,
				ValueType,
				EVerseAccessLevel::Internal,
				FName("RegisteredMissingDeclaringPath"));
			if (DeclaredFieldRow == InvalidRowHandle)
			{
				return;
			}

			const RowHandle InstanceFieldRow = AddInheritedFieldInstance(Derived, Base, ValueType, FName("RegisteredMissingDeclaringPath"));
			ExpectRead(TEXT("Registered inherited field allows declaration module before unmapping"), Base.VerseRow, InstanceFieldRow, EExpectedAccess::Allowed);
			RemoveVersePathRowMappingForTesting(*Storage, Base.Path);

			ExpectRead(TEXT("Registered inherited field requires its declaring class path mapping"), Base.VerseRow, InstanceFieldRow, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("Registered inherited field does not fall back to queried owner mapping"), Derived.VerseRow, InstanceFieldRow, EExpectedAccess::NotAllowed);
		});


		It("AllowsEpicInternalFieldFromDeclaringClassOrEpicDomain", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle FieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("EpicInternal"));
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::EpicInternal);

			ExpectRead(TEXT("Epic internal caller can read EpicInternal field"), EpicModuleRow, FieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Non-Epic declaring class reads its EpicInternal field"), Base.VerseRow, FieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Other non-Epic class in the module is denied"), ValueType.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("Non-Epic subclass is not the declaring class"), Derived.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
		});

		const bool ComponentFieldCases[] = { false, true };
		for (const bool bComponentField : ComponentFieldCases)
		{
			It(bComponentField ? "DeclaringClassReadsLocalNestedComponentAcrossAccessLevels" : "DeclaringClassReadsLocalNestedEntityAcrossAccessLevels",
				[this, bComponentField]()
				{
					if (!RequireReady())
					{
						return;
					}
					FRegisteredClass Base;
					FRegisteredClass Derived;
					FRegisteredClass Unrelated;
					FRegisteredClass ValueType;
					if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
					{
						return;
					}
					const FRegisteredClass FieldValueType = bComponentField ? RegisterComponentClass() : ValueType;
					UBaseVerseSubobject* LocalOwner = NewVerseSubobject(*GetClassDefaultObject(Base), Unrelated, FName("LocalNestedOwner"));
					if (!LocalOwner)
					{
						return;
					}
					const RowHandle OwnerRow = AddObjectRow(*LocalOwner);
					UBaseVerseSubobject* DeclaredValue = nullptr;
					const RowHandle FieldRow = AddFieldWithValue(OwnerRow, *LocalOwner, FieldValueType, FName("LocalDeclaration"), &DeclaredValue);
					if (!DeclaredValue || FieldRow == InvalidRowHandle)
					{
						return;
					}
					if (bComponentField)
					{
						TestNotNull(TEXT("Expected an actual component value."), Cast<verse::transform_component>(DeclaredValue));
					}
					SetWasAdded(*DeclaredValue, true);
					SetOwningAccess(*DeclaredValue, EVerseAccessLevel::Private);
					SetFieldReadAccess(FieldRow, EVerseAccessLevel::Private);

					TestEqual(TEXT("Nested field's declaring owner is its direct owner."), GetFieldOwnerRow(FieldRow), OwnerRow);
					ExpectRead(TEXT("Declaring class reads private local declaration"), Base.VerseRow, FieldRow, EExpectedAccess::Allowed);
					ExpectRead(TEXT("Nested object's class is not the declaring class"), Unrelated.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
					ExpectRead(TEXT("Subclass does not declare a private declaration"), Derived.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
					ExpectRead(TEXT("Same-module class does not declare a private declaration"), ValueType.VerseRow, FieldRow, EExpectedAccess::NotAllowed);

					SetOwningAccess(*DeclaredValue, EVerseAccessLevel::Public);
					SetFieldReadAccess(FieldRow, EVerseAccessLevel::Public);
					ExpectRead(TEXT("Declaring class can make its field public"), Base.VerseRow, FieldRow, EExpectedAccess::Allowed);
					ExpectRead(TEXT("Public declaration permits another class"), Unrelated.VerseRow, FieldRow, EExpectedAccess::Allowed);

					SetOwningAccess(*DeclaredValue, EVerseAccessLevel::EpicInternal);
					SetFieldReadAccess(FieldRow, EVerseAccessLevel::EpicInternal);
					ExpectRead(TEXT("Non-Epic declaring class reads its EpicInternal declaration"), Base.VerseRow, FieldRow, EExpectedAccess::Allowed);
					ExpectRead(TEXT("Epic scope reads EpicInternal declaration"), EpicModuleRow, FieldRow, EExpectedAccess::Allowed);
					ExpectRead(TEXT("Non-Epic peer is not granted declaring-class permission"), ValueType.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
					ExpectRead(TEXT("Non-Epic subclass is not granted declaring-class permission"), Derived.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
				});

			It(bComponentField ? "PreservesNestedComponentDeclarationAcrossPrefabs" : "PreservesNestedEntityDeclarationAcrossPrefabs",
				[this, bComponentField]()
				{
					if (!RequireReady())
					{
						return;
					}
					FRegisteredClass Base;
					FRegisteredClass Derived;
					FRegisteredClass Unrelated;
					FRegisteredClass ValueType;
					if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
					{
						return;
					}
					const FRegisteredClass FieldValueType = bComponentField ? RegisterComponentClass() : ValueType;
					UBaseVerseSubobject* OriginalValue = nullptr;
					const RowHandle OriginalFieldRow = AddRegisteredDeclarationField(
						Unrelated, FieldValueType, EVerseAccessLevel::Private, FName("OriginalPrivate"), &OriginalValue);
					UBaseVerseSubobject* PlacedOwner = NewVerseSubobject(*GetClassDefaultObject(Base), Unrelated, FName("PlacedOwner"));
					if (!OriginalValue || !PlacedOwner || OriginalFieldRow == InvalidRowHandle)
					{
						return;
					}
					const RowHandle PlacedOwnerRow = AddObjectRow(*PlacedOwner);
					UBaseVerseSubobject* InheritedValue = NewVerseSubobject(*PlacedOwner, FieldValueType, FName("OriginalPrivate"));
					if (!InheritedValue)
					{
						return;
					}
					CacheArchetype(*InheritedValue, *OriginalValue);
					SetWasAdded(*InheritedValue, false);
					const RowHandle InheritedFieldRow = AddFieldRow(PlacedOwnerRow, AddObjectRow(*InheritedValue));
					if (bComponentField)
					{
						TestNotNull(TEXT("Expected an inherited component value."), Cast<verse::transform_component>(InheritedValue));
					}
					ExpectRead(TEXT("Original prefab reads its inherited private declaration"), Unrelated.VerseRow, InheritedFieldRow, EExpectedAccess::Allowed);
					ExpectRead(TEXT("Containing prefab does not declare the original private field"), Base.VerseRow, InheritedFieldRow, EExpectedAccess::NotAllowed);
					const RowHandle OriginalOwnerRow = GetFieldOwnerRow(OriginalFieldRow);
					AddFieldRow(AddCdoObjectRow(Base), OriginalOwnerRow);
					ExpectRead(TEXT("Enclosing field ownership does not change the original declaring class"), Unrelated.VerseRow, InheritedFieldRow, EExpectedAccess::Allowed);
					ExpectRead(TEXT("Enclosing field owner cannot read the original private declaration"), Base.VerseRow, InheritedFieldRow, EExpectedAccess::NotAllowed);

					UBaseVerseSubobject* ExtensionValue = NewVerseSubobject(*PlacedOwner, FieldValueType, FName("LocalExtension"));
					if (!ExtensionValue)
					{
						return;
					}
					SetWasAdded(*ExtensionValue, true);
					SetOwningAccess(*ExtensionValue, EVerseAccessLevel::Private);
					const RowHandle ExtensionFieldRow = AddFieldRow(PlacedOwnerRow, AddMappedObjectRow(*ExtensionValue));
					SetFieldReadAccess(ExtensionFieldRow, EVerseAccessLevel::Private);
					ExpectRead(TEXT("Containing prefab declares the local extension"), Base.VerseRow, ExtensionFieldRow, EExpectedAccess::Allowed);
					ExpectRead(TEXT("Object class does not declare another prefab's extension"), Unrelated.VerseRow, ExtensionFieldRow, EExpectedAccess::NotAllowed);

					UBaseVerseSubobject* DerivedOwner = NewVerseSubobject(*GetClassDefaultObject(Derived), Unrelated, FName("PlacedOwner"));
					if (!DerivedOwner)
					{
						return;
					}
					UBaseVerseSubobject* DerivedExtension = NewVerseSubobject(*DerivedOwner, FieldValueType, FName("LocalExtension"));
					if (!DerivedExtension)
					{
						return;
					}
					CacheArchetype(*DerivedExtension, *ExtensionValue);
					SetWasAdded(*DerivedExtension, false);
					const RowHandle DerivedFieldRow = AddFieldRow(AddObjectRow(*DerivedOwner), AddObjectRow(*DerivedExtension));
					ExpectRead(TEXT("Inherited extension retains its original declaring class"), Base.VerseRow, DerivedFieldRow, EExpectedAccess::Allowed);
					ExpectRead(TEXT("Derived prefab does not declare the inherited extension"), Derived.VerseRow, DerivedFieldRow, EExpectedAccess::NotAllowed);
					ExpectRead(TEXT("Shared object type does not grant inherited extension access"), Unrelated.VerseRow, DerivedFieldRow, EExpectedAccess::NotAllowed);
				});
		}

		It("AllowsNativeClassToReadItsPrivateField", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}
			UClass* NativeClass = verse::entity::StaticClass();
			if (!TestNull(TEXT("Native entity class is not Blueprint generated."), Cast<UBlueprintGeneratedClass>(NativeClass))
				|| !TestTrue(TEXT("Native entity class has a Verse path."), NativeClass->GetVersePath().IsValid()))
			{
				return;
			}
			UObject* NativeCDO = NativeClass->GetDefaultObject(false);
			if (!TestNotNull(TEXT("Native entity class already has a default object."), NativeCDO))
			{
				return;
			}
			const FString NativePath = NormalizedPathFor(*NativeClass);
			RowHandle NativeVerseRow = LookupPathRow(NativePath);
			SharedClassMappings.Add(FSharedClassMapping{
				.Class = NativeClass,
				.Path = NativePath,
				.VerseRow = NativeVerseRow,
				.TypeRow = Storage->LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKeyView(NativeClass)),
			});
			if (NativeVerseRow == InvalidRowHandle)
			{
				NativeVerseRow = AddPathRow(EVersePathKind::Class, NativePath, ModuleARow);
				SetClassAccess(NativeVerseRow, EVerseAccessLevel::Public);
			}
			if (!TestTrue(TEXT("Native entity class Verse row is available."), Storage->IsRowAvailable(NativeVerseRow)))
			{
				return;
			}
			const RowHandle FieldRow = AddFieldRow(AddObjectRow(*NativeCDO, true));
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Private);
			ExpectRead(TEXT("Native class reads its own private field"), NativeVerseRow, FieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Another prefab cannot read the native class's private field"), Base.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
		});

		It("PreservesNestedDeclaringClassWithExternalPackage", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}
			UObject* BaseCDO = GetClassDefaultObject(Base);
			UBaseVerseSubobject* Owner = NewVerseSubobject(*BaseCDO, Unrelated, FName("ExternalOwner"));
			if (!Owner)
			{
				return;
			}
			UBaseVerseSubobject* DeclaredValue = nullptr;
			const RowHandle FieldRow = AddFieldWithValue(AddObjectRow(*Owner), *Owner, ValueType, FName("ExternalValue"), &DeclaredValue);
			if (!DeclaredValue)
			{
				return;
			}
			SetWasAdded(*DeclaredValue, true);
			SetOwningAccess(*DeclaredValue, EVerseAccessLevel::Private);
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Private);
			const FString PackageName = FString::Printf(TEXT("/Temp/VerseAccessProvider%s"), *RunId);
			UPackage* ExternalPackage = CreatePackage(*PackageName);
			if (!TestNotNull(TEXT("Expected a temporary external package."), ExternalPackage))
			{
				return;
			}
			ExternalPackage->SetFlags(RF_Transient);
			ExternalPackage->AddToRoot();
			RootedObjects.Add(ExternalPackage);
			UPackage* OriginalOwnerPackage = Owner->GetExternalPackage();
			UPackage* OriginalValuePackage = DeclaredValue->GetExternalPackage();
			{
				const FScopedExternalPackage OwnerPackageGuard(*Owner, ExternalPackage);
				const FScopedExternalPackage ValuePackageGuard(*DeclaredValue, ExternalPackage);
				TestEqual(TEXT("Owner uses the external package."), Owner->GetPackage(), ExternalPackage);
				TestEqual(TEXT("Value uses the external package."), DeclaredValue->GetPackage(), ExternalPackage);
				TestEqual(TEXT("Owner retains its physical serialized root."), Owner->GetOutermostObject(), BaseCDO);
				TestEqual(TEXT("Value retains its physical serialized root."), DeclaredValue->GetOutermostObject(), BaseCDO);
				ExpectRead(TEXT("External package does not change the declaring prefab"), Base.VerseRow, FieldRow, EExpectedAccess::Allowed);
				ExpectRead(TEXT("External owner's object class is not the declaring prefab"), Unrelated.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
			}
			TestEqual(TEXT("Owner's original external package is restored."), Owner->GetExternalPackage(), OriginalOwnerPackage);
			TestEqual(TEXT("Value's original external package is restored."), DeclaredValue->GetExternalPackage(), OriginalValuePackage);
			ExpectRead(TEXT("Restoring external packages preserves declaring-class access"), Base.VerseRow, FieldRow, EExpectedAccess::Allowed);
		});

		It("StopsAtLocalDeclarationWithoutAuthoredAccess", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}
			UBaseVerseSubobject* RestrictedArchetype = nullptr;
			AddRegisteredDeclarationField(Base, ValueType, EVerseAccessLevel::Private, FName("RestrictedArchetype"), &RestrictedArchetype);
			UBaseVerseSubobject* LocalValue = NewVerseSubobject(*GetClassDefaultObject(Derived), ValueType, FName("NewDeclaration"));
			if (!RestrictedArchetype || !LocalValue)
			{
				return;
			}
			CacheArchetype(*LocalValue, *RestrictedArchetype);
			SetWasAdded(*LocalValue, true);
			UE::AccessSpecifier::SetOwningFieldAccessSpecifier(LocalValue, FVerseAccessSpecifier{});
			const RowHandle FieldRow = AddFieldRow(AddCdoObjectRow(Derived), AddObjectRow(*LocalValue));

			const TOptional<EVerseAccessLevel> Level = Provider->GetFieldAccessLevel(*Storage, FieldRow, EVerseAccessVerb::Read);
			TestFalse(TEXT("A local unset declaration does not inherit its archetype's Private setting."), Level.IsSet());
			ExpectRead(TEXT("Unset declaration uses the Public default for its declaring class"), Derived.VerseRow, FieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Unset declaration uses the Public default for another class"), Unrelated.VerseRow, FieldRow, EExpectedAccess::Allowed);
		});

		It("SkipsRegisteredInheritedSpecifierWhenArchetypeWasNotAddedHere", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}
			UBaseVerseSubobject* OriginalValue = nullptr;
			AddRegisteredDeclarationField(Base, ValueType, EVerseAccessLevel::Internal, FName("RegisteredMirror"), &OriginalValue);
			UBaseVerseSubobject* MirrorValue = NewVerseSubobject(*GetClassDefaultObject(Derived), ValueType, FName("RegisteredMirror"));
			if (!OriginalValue || !MirrorValue)
			{
				return;
			}
			SetOwningAccess(*MirrorValue, EVerseAccessLevel::Private);
			CacheArchetype(*MirrorValue, *OriginalValue);
			SetWasAdded(*MirrorValue, false);
			const RowHandle MirrorFieldRow = AddFieldRow(AddCdoObjectRow(Derived), AddMappedObjectRow(*MirrorValue));
			TestFalse(TEXT("Inherited mirror has no authored access column."), HasAuthoredFieldReadAccess(MirrorFieldRow));
			const RowHandle InstanceFieldRow = AddInheritedFieldInstance(Unrelated, Derived, ValueType, FName("RegisteredMirror"));

			const TOptional<EVerseAccessLevel> Level = Provider->GetFieldAccessLevel(*Storage, InstanceFieldRow, EVerseAccessVerb::Read);
			TestTrue(TEXT("Registered mirror preserves the original Internal setting."), Level.IsSet() && Level.GetValue() == EVerseAccessLevel::Internal);
			ExpectRead(TEXT("Registered mirror resolves the original declaration scope"), Base.VerseRow, InstanceFieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Registered mirror's object class is not the declaring class"), Derived.VerseRow, InstanceFieldRow, EExpectedAccess::NotAllowed);
		});


		It("AuthorsAccessOnDeclaringFieldRow", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle FieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("AuthoredPrivate"));

			const TValueOrError<void, UE::UnifiedError::FError> SetResult =
				TrySetFieldAccess(FieldRow, EFieldVerb::Read, EVerseAccessLevel::Private);
			TestTrue(TEXT("A declaring field row accepts an authored level."), SetResult.HasValue());

			const TOptional<EVerseAccessLevel> Authored = FindAuthoredAccess(FieldRow, EFieldVerb::Read);
			TestTrue(TEXT("The authored level reads back."), Authored.IsSet() && Authored.GetValue() == EVerseAccessLevel::Private);

			const TOptional<EVerseAccessLevel> Effective = Provider->GetFieldAccessLevel(*Storage, FieldRow, EVerseAccessVerb::Read);
			TestTrue(TEXT("The provider resolves the authored level."), Effective.IsSet() && Effective.GetValue() == EVerseAccessLevel::Private);
			ExpectRead(TEXT("Authored Private allows the declaring class"), Base.VerseRow, FieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Authored Private denies a subclass"), Derived.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
		});

		It("AuthorsProtectedAccessOnDeclaringFieldRow", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle FieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("AuthoredProtected"));

			const TValueOrError<void, UE::UnifiedError::FError> SetResult =
				UE::Editor::DataStorage::SetFieldAccess(*Storage, FieldRow, EVerseAccessVerb::Read, EVerseAccessLevel::Protected);
			TestTrue(TEXT("The checked setter accepts Protected on a declaring field row."), SetResult.HasValue());

			const TOptional<EVerseAccessLevel> Authored = FindAuthoredAccess(FieldRow, EFieldVerb::Read);
			TestTrue(TEXT("The authored Protected level reads back."), Authored.IsSet() && Authored.GetValue() == EVerseAccessLevel::Protected);

			const TOptional<EVerseAccessLevel> Effective = Provider->GetFieldAccessLevel(*Storage, FieldRow, EVerseAccessVerb::Read);
			TestTrue(TEXT("The provider resolves the authored Protected level."),
				Effective.IsSet() && Effective.GetValue() == EVerseAccessLevel::Protected);
			ExpectRead(TEXT("Authored Protected allows the declaring class"), Base.VerseRow, FieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Authored Protected allows a subclass"), Derived.VerseRow, FieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Authored Protected denies an unrelated class"), Unrelated.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
		});

		It("RefusesToAuthorAccessOnInheritedFieldRow", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			AddRegisteredDeclarationField(Base, ValueType, EVerseAccessLevel::Internal, FName("GuardedInherited"));
			const RowHandle InstanceFieldRow = AddInheritedFieldInstance(Derived, Base, ValueType, FName("GuardedInherited"));
			TestFalse(TEXT("The instance row is not a declaration."), UE::EntityEditor::VerseFields::IsFieldDeclaredHere(*Storage, InstanceFieldRow));

			const TValueOrError<void, UE::UnifiedError::FError> SetResult =
				TrySetFieldAccess(InstanceFieldRow, EFieldVerb::Read, EVerseAccessLevel::Private);
			TestTrue(TEXT("An inherited field row refuses an authored level as FieldNotDeclaredHere."),
				SetResult.HasError() && SetResult.GetError() == UE::EntityEditor::VerseFields::FieldNotDeclaredHere);
			TestFalse(TEXT("Nothing was written to the inherited row."), HasAuthoredFieldReadAccess(InstanceFieldRow));
			ExpectRead(TEXT("The declaring module still reads the inherited field"), Base.VerseRow, InstanceFieldRow, EExpectedAccess::Allowed);
			ExpectRead(TEXT("The instance module still cannot read it"), Derived.VerseRow, InstanceFieldRow, EExpectedAccess::NotAllowed);
		});

		It("RefusesToAuthorAccessOnRowsThatCannotDeclare", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle ValuelessFieldRow = AddFieldRow(BaseOwnerRow);

			const TValueOrError<void, UE::UnifiedError::FError> ValuelessResult =
				TrySetFieldAccess(ValuelessFieldRow, EFieldVerb::Read, EVerseAccessLevel::Private);
			TestTrue(TEXT("A field with no value cannot declare, so it refuses as FieldNotDeclaredHere."),
				ValuelessResult.HasError() && ValuelessResult.GetError() == UE::EntityEditor::VerseFields::FieldNotDeclaredHere);
			TestFalse(TEXT("Nothing was written to the valueless row."), HasAuthoredFieldReadAccess(ValuelessFieldRow));

			const TValueOrError<void, UE::UnifiedError::FError> NotAFieldResult =
				TrySetFieldAccess(BaseOwnerRow, EFieldVerb::Read, EVerseAccessLevel::Private);
			TestTrue(TEXT("A row that is not a Field row refuses as NotAFieldRow."),
				NotAFieldResult.HasError() && NotAFieldResult.GetError() == UE::EntityEditor::VerseFields::NotAFieldRow);
		});

		It("RestoresTheFieldStateFromTheTransactionAnnotation", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UBaseVerseSubobject* DeclaredValue = nullptr;
			const RowHandle FieldRow =
				AddRegisteredDeclarationField(Base, ValueType, EVerseAccessLevel::Internal, FName("UndoneAccess"), &DeclaredValue);
			if (!TestNotNull(TEXT("The declared value exists."), DeclaredValue))
			{
				return;
			}

			const TSharedPtr<ITransactionObjectAnnotation> Annotation = UE::EntityEditor::VerseFields::MakeFieldTransactionAnnotation(DeclaredValue);
			if (!TestTrue(TEXT("An annotation is made for the value."), Annotation.IsValid()))
			{
				return;
			}

			TestTrue(TEXT("Setting succeeds."), TrySetFieldAccess(FieldRow, EFieldVerb::Read, EVerseAccessLevel::Private).HasValue());
			TestTrue(TEXT("Construct set."), TrySetFieldAccess(FieldRow, EFieldVerb::Construct, EVerseAccessLevel::Private).HasValue());
			TestTrue(TEXT("Marking var succeeds."), UE::EntityEditor::VerseFields::SetFieldVar(*Storage, FieldRow, /*bIsVar=*/ true).HasValue());

			UE::EntityEditor::VerseFields::RestoreFieldTransactionAnnotation(*DeclaredValue, *Annotation);
			const TOptional<EVerseAccessLevel> Read = FindAuthoredAccess(FieldRow, EFieldVerb::Read);
			TestTrue(TEXT("Read is back to the captured level."), Read.IsSet() && Read.GetValue() == EVerseAccessLevel::Internal);
			TestFalse(TEXT("Construct is back to unset."), FindAuthoredAccess(FieldRow, EFieldVerb::Construct).IsSet());
			TestFalse(TEXT("The var tag is back to the captured state."), UE::EntityEditor::VerseFields::IsFieldVar(*Storage, FieldRow));

			// The default-instance annotation captures nothing, so restoring it changes nothing.
			const TSharedPtr<ITransactionObjectAnnotation> DefaultAnnotation = UE::EntityEditor::VerseFields::MakeFieldTransactionAnnotation(nullptr);
			TestTrue(TEXT("Setting succeeds."), TrySetFieldAccess(FieldRow, EFieldVerb::Read, EVerseAccessLevel::Private).HasValue());
			UE::EntityEditor::VerseFields::RestoreFieldTransactionAnnotation(*DeclaredValue, *DefaultAnnotation);
			const TOptional<EVerseAccessLevel> Unchanged = FindAuthoredAccess(FieldRow, EFieldVerb::Read);
			TestTrue(TEXT("The default-instance annotation leaves Read alone."),
				Unchanged.IsSet() && Unchanged.GetValue() == EVerseAccessLevel::Private);
		});

		It("ResolvesFieldAccessFromTheDeclaration", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			AddRegisteredDeclarationField(Base, ValueType, EVerseAccessLevel::Internal, FName("ResolvedInherited"));
			const RowHandle InstanceFieldRow = AddInheritedFieldInstance(Derived, Base, ValueType, FName("ResolvedInherited"));
			const TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> Inherited =
				UE::EntityEditor::VerseFields::GetFieldAccess(*Storage, InstanceFieldRow, EFieldVerb::Read);
			TestTrue(TEXT("An inherited field reads its declaration's level."),
				Inherited.HasValue() && Inherited.GetValue() == EVerseAccessLevel::Internal);

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle FieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("ResolvedDefault"));
			const TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> Default =
				UE::EntityEditor::VerseFields::GetFieldAccess(*Storage, FieldRow, EFieldVerb::Read);
			TestTrue(TEXT("A declaration that authors nothing is Public."), Default.HasValue() && Default.GetValue() == EVerseAccessLevel::Public);

			const TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> LetWrite =
				UE::EntityEditor::VerseFields::GetFieldAccess(*Storage, FieldRow, EFieldVerb::Write);
			TestTrue(TEXT("Write on a let-bound field is FieldNotVar."),
				LetWrite.HasError() && LetWrite.GetError() == UE::EntityEditor::VerseFields::FieldNotVar);

			const TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> NotAField =
				UE::EntityEditor::VerseFields::GetFieldAccess(*Storage, BaseOwnerRow, EFieldVerb::Read);
			TestTrue(TEXT("A non-field row is NotAFieldRow."),
				NotAField.HasError() && NotAField.GetError() == UE::EntityEditor::VerseFields::NotAFieldRow);
		});

		It("ClearsAuthoredAccess", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle FieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("ClearedAccess"));
			TestTrue(TEXT("Setting succeeds."), TrySetFieldAccess(FieldRow, EFieldVerb::Read, EVerseAccessLevel::Private).HasValue());
			TestTrue(TEXT("The level is present."), HasAuthoredFieldReadAccess(FieldRow));

			TestTrue(TEXT("Clearing succeeds."), TryClearAuthoredAccess(FieldRow, EFieldVerb::Read).HasValue());
			TestFalse(TEXT("The level is gone."), HasAuthoredFieldReadAccess(FieldRow));
			TestFalse(TEXT("The level reads as absent."), FindAuthoredAccess(FieldRow, EFieldVerb::Read).IsSet());
			TestTrue(TEXT("Clearing again is harmless."), TryClearAuthoredAccess(FieldRow, EFieldVerb::Read).HasValue());

			AddRegisteredDeclarationField(Base, ValueType, EVerseAccessLevel::Internal, FName("ClearedInherited"));
			const RowHandle InstanceFieldRow = AddInheritedFieldInstance(Derived, Base, ValueType, FName("ClearedInherited"));
			TestTrue(TEXT("Clearing an inherited row is allowed."), TryClearAuthoredAccess(InstanceFieldRow, EFieldVerb::Read).HasValue());
		});

		It("KeepsAuthoredAccessPerVerbIndependent", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle FieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("PerVerbAccess"));
			TestTrue(TEXT("Marking var succeeds."), UE::EntityEditor::VerseFields::SetFieldVar(*Storage, FieldRow, /*bIsVar=*/ true).HasValue());
			TestTrue(TEXT("Read set."), TrySetFieldAccess(FieldRow, EFieldVerb::Read, EVerseAccessLevel::Private).HasValue());
			TestTrue(TEXT("Write set."), TrySetFieldAccess(FieldRow, EFieldVerb::Write, EVerseAccessLevel::Internal).HasValue());
			TestTrue(TEXT("Construct set."), TrySetFieldAccess(FieldRow, EFieldVerb::Construct, EVerseAccessLevel::Public).HasValue());

			const TOptional<EVerseAccessLevel> Read = FindAuthoredAccess(FieldRow, EFieldVerb::Read);
			const TOptional<EVerseAccessLevel> Write = FindAuthoredAccess(FieldRow, EFieldVerb::Write);
			const TOptional<EVerseAccessLevel> Construct = FindAuthoredAccess(FieldRow, EFieldVerb::Construct);
			TestTrue(TEXT("Read keeps its own level."), Read.IsSet() && Read.GetValue() == EVerseAccessLevel::Private);
			TestTrue(TEXT("Write keeps its own level."), Write.IsSet() && Write.GetValue() == EVerseAccessLevel::Internal);
			TestTrue(TEXT("Construct keeps its own level."), Construct.IsSet() && Construct.GetValue() == EVerseAccessLevel::Public);

			TestTrue(TEXT("Clearing Write succeeds."), TryClearAuthoredAccess(FieldRow, EFieldVerb::Write).HasValue());
			TestFalse(TEXT("Write is gone."), FindAuthoredAccess(FieldRow, EFieldVerb::Write).IsSet());
			TestTrue(TEXT("Read is untouched."), FindAuthoredAccess(FieldRow, EFieldVerb::Read).IsSet());
		});

		It("GatesWriteAccessOnTheVarTag", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle FieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("VarGatedAccess"));
			TestFalse(TEXT("The field starts let-bound."), UE::EntityEditor::VerseFields::IsFieldVar(*Storage, FieldRow));
			const TValueOrError<void, UE::UnifiedError::FError> LetWriteResult =
				TrySetFieldAccess(FieldRow, EFieldVerb::Write, EVerseAccessLevel::Internal);
			TestTrue(TEXT("Setting Write on a let-bound field is FieldNotVar."),
				LetWriteResult.HasError() && LetWriteResult.GetError() == UE::EntityEditor::VerseFields::FieldNotVar);
			TestFalse(TEXT("Write resolves to nothing on a let-bound field."),
				Provider->GetFieldAccessLevel(*Storage, FieldRow, EVerseAccessVerb::Write).IsSet());

			TestTrue(TEXT("Marking var succeeds."), UE::EntityEditor::VerseFields::SetFieldVar(*Storage, FieldRow, /*bIsVar=*/ true).HasValue());
			TestTrue(TEXT("The field is now var."), UE::EntityEditor::VerseFields::IsFieldVar(*Storage, FieldRow));
			TestTrue(TEXT("Write set."), TrySetFieldAccess(FieldRow, EFieldVerb::Write, EVerseAccessLevel::Internal).HasValue());
			const TOptional<EVerseAccessLevel> WriteLevel = Provider->GetFieldAccessLevel(*Storage, FieldRow, EVerseAccessVerb::Write);
			TestTrue(TEXT("Write now resolves to the authored level."), WriteLevel.IsSet() && WriteLevel.GetValue() == EVerseAccessLevel::Internal);

			TestTrue(TEXT("Marking let-bound succeeds."), UE::EntityEditor::VerseFields::SetFieldVar(*Storage, FieldRow, /*bIsVar=*/ false).HasValue());
			TestFalse(TEXT("The var tag is gone."), UE::EntityEditor::VerseFields::IsFieldVar(*Storage, FieldRow));
			TestFalse(TEXT("Write resolves to nothing once let-bound again."),
				Provider->GetFieldAccessLevel(*Storage, FieldRow, EVerseAccessVerb::Write).IsSet());

			TestFalse(TEXT("The field starts overridable."), UE::EntityEditor::VerseFields::IsFieldFinal(*Storage, FieldRow));
			TestTrue(TEXT("Marking final succeeds."), UE::EntityEditor::VerseFields::SetFieldFinal(*Storage, FieldRow, /*bIsFinal=*/ true).HasValue());
			TestTrue(TEXT("The field is now final."), UE::EntityEditor::VerseFields::IsFieldFinal(*Storage, FieldRow));
			TestTrue(TEXT("Marking overridable succeeds."), UE::EntityEditor::VerseFields::SetFieldFinal(*Storage, FieldRow, /*bIsFinal=*/ false).HasValue());
			TestFalse(TEXT("The final tag is gone."), UE::EntityEditor::VerseFields::IsFieldFinal(*Storage, FieldRow));

			const TValueOrError<void, UE::UnifiedError::FError> VarResult =
				UE::EntityEditor::VerseFields::SetFieldVar(*Storage, BaseOwnerRow, /*bIsVar=*/ true);
			TestTrue(TEXT("A non-field row cannot be marked var."),
				VarResult.HasError() && VarResult.GetError() == UE::EntityEditor::VerseFields::NotAFieldRow);
			const TValueOrError<void, UE::UnifiedError::FError> FinalResult =
				UE::EntityEditor::VerseFields::SetFieldFinal(*Storage, BaseOwnerRow, /*bIsFinal=*/ true);
			TestTrue(TEXT("A non-field row cannot be marked final."),
				FinalResult.HasError() && FinalResult.GetError() == UE::EntityEditor::VerseFields::NotAFieldRow);
		});

		It("ReportsFieldOwnerAndValueRows", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle FieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueType, FName("OwnedValue"));

			TestEqual(TEXT("The owner is the entity row the field was added to."), GetFieldOwnerRow(FieldRow), BaseOwnerRow);
			TestTrue(TEXT("The value is an assigned row."), Storage->IsRowAssigned(GetFieldValueRow(FieldRow)));

			const RowHandle ValuelessFieldRow = AddFieldRow(InvalidRowHandle);
			TestEqual(TEXT("A field with no value finds none."), GetFieldValueRow(ValuelessFieldRow), InvalidRowHandle);
			TestEqual(TEXT("A field with no owner finds none."), GetFieldOwnerRow(ValuelessFieldRow), InvalidRowHandle);
			const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> NotAFieldOwner =
				UE::EntityEditor::VerseFields::GetFieldOwnerRow(*Storage, BaseOwnerRow);
			TestTrue(TEXT("A non-field row's owner is NotAFieldRow."),
				NotAFieldOwner.HasError() && NotAFieldOwner.GetError() == UE::EntityEditor::VerseFields::NotAFieldRow);
			const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> NotAFieldValue =
				UE::EntityEditor::VerseFields::GetFieldValueRow(*Storage, BaseOwnerRow);
			TestTrue(TEXT("A non-field row's value is NotAFieldRow."),
				NotAFieldValue.HasError() && NotAFieldValue.GetError() == UE::EntityEditor::VerseFields::NotAFieldRow);

			const RowHandle ComponentFieldRow = AddComponentFieldRowWithoutValue(BaseOwnerRow);
			TestTrue(TEXT("An entity field is a field row."), UE::EntityEditor::VerseFields::IsFieldRow(*Storage, ValuelessFieldRow));
			TestTrue(TEXT("A component field is a field row."), UE::EntityEditor::VerseFields::IsFieldRow(*Storage, ComponentFieldRow));
			TestFalse(TEXT("An owner row is not a field row."), UE::EntityEditor::VerseFields::IsFieldRow(*Storage, BaseOwnerRow));
		});

		It("SwapsTheValueNameAndReturnsThePreviousOne", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const RowHandle FieldRow = AddFieldRow(InvalidRowHandle);

			const TValueOrError<FName, UE::UnifiedError::FError> Previous =
				UE::EntityEditor::VerseFields::SetFieldValueName(*Storage, FieldRow, FName("RenamedValue"));
			TestTrue(TEXT("Setting returns the staged value name."), Previous.HasValue() && Previous.GetValue() == FName("SyntheticFieldValue"));

			const TValueOrError<FName, UE::UnifiedError::FError> RolledBack =
				UE::EntityEditor::VerseFields::SetFieldValueName(*Storage, FieldRow, FName("SyntheticFieldValue"));
			TestTrue(TEXT("Setting again returns the renamed value name."), RolledBack.HasValue() && RolledBack.GetValue() == FName("RenamedValue"));

			const TValueOrError<FName, UE::UnifiedError::FError> NotAField =
				UE::EntityEditor::VerseFields::SetFieldValueName(*Storage, InvalidRowHandle, FName("Unused"));
			TestTrue(TEXT("A non-field row has no value name to set."),
				NotAField.HasError() && NotAField.GetError() == UE::EntityEditor::VerseFields::NotAFieldRow);
		});

		It("RemovesEveryFieldRowOwnedByAnEntityRow", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle OtherOwnerRow = AddCdoObjectRow(Derived);
			const RowHandle FirstFieldRow = AddFieldRow(BaseOwnerRow);
			const RowHandle SecondFieldRow = AddFieldRow(BaseOwnerRow);
			const RowHandle OtherFieldRow = AddFieldRow(OtherOwnerRow);

			TestEqual(TEXT("Both owned fields were removed."), UE::EntityEditor::VerseFields::RemoveFieldRowsOwnedBy(*Storage, BaseOwnerRow), 2);
			TestFalse(TEXT("The first owned field is gone."), Storage->IsRowAvailable(FirstFieldRow));
			TestFalse(TEXT("The second owned field is gone."), Storage->IsRowAvailable(SecondFieldRow));
			TestTrue(TEXT("A field owned by another entity survives."), Storage->IsRowAvailable(OtherFieldRow));
			TestEqual(TEXT("An unassigned owner removes nothing."), UE::EntityEditor::VerseFields::RemoveFieldRowsOwnedBy(*Storage, InvalidRowHandle), 0);
		});

		It("RejectsUnassignedRowsWhenStagingAFieldRow", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const RowHandle StaleRow = AddFieldRow(InvalidRowHandle);
			Storage->RemoveRow(StaleRow);
			TestFalse(TEXT("The staged row is now stale."), Storage->IsRowAssigned(StaleRow));

			const RowHandle StaleOwner = UE::EntityEditor::VerseFields::AddEntityFieldRowForTesting(
				*Storage, StaleRow, InvalidRowHandle, FName("StaleOwner"));
			TestEqual(TEXT("A stale owner is refused."), StaleOwner, InvalidRowHandle);

			const RowHandle StaleValue = UE::EntityEditor::VerseFields::AddEntityFieldRowForTesting(
				*Storage, InvalidRowHandle, StaleRow, FName("StaleValue"));
			TestEqual(TEXT("A stale value is refused."), StaleValue, InvalidRowHandle);

			// Anything created despite the refusal would otherwise outlive the test.
			if (StaleOwner != InvalidRowHandle)
			{
				RowsToRemove.Add(StaleOwner);
			}
			if (StaleValue != InvalidRowHandle)
			{
				RowsToRemove.Add(StaleValue);
			}
		});

		It("DeniesFieldWhenDeclaringClassCannotReadAnyValueType", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}
			SetSuperClassRow(ValueType.TypeRow, InvalidRowHandle);
			UBaseVerseSubobject* DeclaredValue = nullptr;
			const RowHandle FieldRow = AddFieldWithValue(
				AddCdoObjectRow(Base), *GetClassDefaultObject(Base), ValueType, FName("HiddenValueType"), &DeclaredValue);
			if (!DeclaredValue)
			{
				return;
			}
			SetOwningAccess(*DeclaredValue, EVerseAccessLevel::Private);
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Private);
			ExpectRead(TEXT("Declaring class reads the field while its value type is public"), Base.VerseRow, FieldRow, EExpectedAccess::Allowed);
			SetClassAccess(ValueType.VerseRow, EVerseAccessLevel::Private);
			ExpectReadNoVisibleType(TEXT("Declaring-class permission cannot expose an inaccessible value type"), Base.VerseRow, FieldRow, EExpectedAccess::NotAllowed);
			const TOptional<EVerseAccessLevel> Level = Provider->GetFieldAccessLevel(*Storage, FieldRow, EVerseAccessVerb::Read);
			TestTrue(TEXT("Hidden value type leaves the authored Private setting intact."), Level.IsSet() && Level.GetValue() == EVerseAccessLevel::Private);
		});

		It("ReturnsPartialWhenValueTypeIsHiddenButReadableAncestorExists", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UEntityPrefab* ValueChildPrefab = CreateTestPrefab(TEXT("AccessValueChild"), ValueType.Class);
			if (!ValueChildPrefab)
			{
				return;
			}
			FRegisteredClass ValueChild = RegisterClassInModule(*ValueChildPrefab, ModuleBRow, EVerseAccessLevel::Private);
			ValueChild.TypeRow = RegisterTypeForClass(ValueChild);
			SetSuperClassRow(ValueChild.TypeRow, ValueType.TypeRow);

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle BaseOwnerRow = AddCdoObjectRow(Base);
			const RowHandle FieldRow = AddFieldWithValue(BaseOwnerRow, *BaseCDO, ValueChild, FName("PartialValueType"));
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Private);

			const FVerseAccessResult Result = Provider->CanRead(*Storage, Base.VerseRow, FieldRow);
			TestTrue(TEXT("Field with hidden value type is visible through readable ancestor."), IsAllowed(Result));
			if (IsAllowed(Result))
			{
				TestEqual(TEXT("The result presents the value as the readable ancestor TypeInfo row."), Result.GetValue().VisibleTypeRow, ValueType.TypeRow);
				const UClass* ExpectedVisibleClass = ValueType.Class;
				TestEqual(TEXT("The result presents the value as the readable ancestor class."), Result.GetValue().VisibleClass, ExpectedVisibleClass);
			}
			const TOptional<EVerseAccessLevel> Level = Provider->GetFieldAccessLevel(*Storage, FieldRow, EVerseAccessVerb::Read);
			TestTrue(TEXT("Private declaration remains authored after partial type visibility."), Level.IsSet() && Level.GetValue() == EVerseAccessLevel::Private);
		});

		It("ReturnsVisibleTypeForDirectTypeInfoAccess", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UEntityPrefab* ValueChildPrefab = CreateTestPrefab(TEXT("DirectAccessValueChild"), ValueType.Class);
			if (!ValueChildPrefab)
			{
				return;
			}
			FRegisteredClass ValueChild = RegisterClassInModule(*ValueChildPrefab, ModuleBRow, EVerseAccessLevel::Private);
			ValueChild.TypeRow = RegisterTypeForClass(ValueChild);
			SetSuperClassRow(ValueChild.TypeRow, ValueType.TypeRow);

			const UClass* ExpectedVisibleClass = ValueType.Class;
			const FVerseAccessResult OwnTypeResult = Provider->CanRead(*Storage, Base.VerseRow, ValueType.TypeRow);
			TestTrue(TEXT("Direct TypeInfo read is allowed."), IsAllowed(OwnTypeResult));
			if (IsAllowed(OwnTypeResult))
			{
				TestEqual(TEXT("A readable TypeInfo read reports the target TypeInfo row."), OwnTypeResult.GetValue().VisibleTypeRow, ValueType.TypeRow);
				TestEqual(TEXT("A readable TypeInfo read reports the target class."), OwnTypeResult.GetValue().VisibleClass, ExpectedVisibleClass);
			}

			const FVerseAccessResult AncestorResult = Provider->CanRead(*Storage, Base.VerseRow, ValueChild.TypeRow);
			TestTrue(TEXT("Direct TypeInfo read of an unreadable type is allowed through a readable ancestor."), IsAllowed(AncestorResult));
			if (IsAllowed(AncestorResult))
			{
				TestEqual(TEXT("The read reports the readable ancestor TypeInfo row."), AncestorResult.GetValue().VisibleTypeRow, ValueType.TypeRow);
				TestEqual(TEXT("The read reports the readable ancestor class."), AncestorResult.GetValue().VisibleClass, ExpectedVisibleClass);
			}

			TestFalse(TEXT("Constructing an unreadable type is not allowed through a constructible supertype."),
				IsAllowed(Provider->CanConstruct(*Storage, Base.VerseRow, ValueChild.TypeRow)));
			TestEqual(TEXT("A TypeInfo row inherits like its Verse path row."),
				ToExpectedAccess(Provider->CanInherit(*Storage, Base.VerseRow, ValueType.TypeRow)),
				ToExpectedAccess(Provider->CanInherit(*Storage, Base.VerseRow, ValueType.VerseRow)));
		});

		It("ShowsUnsetFieldsAddedUnderLevelGroups", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			UEntityPrefab* ValuePrefab = CreateTestPrefab(TEXT("LevelAddedValue"));
			if (!ValuePrefab)
			{
				return;
			}
			FRegisteredClass ValueType = RegisterClassInModule(*ValuePrefab, ModuleARow);
			ValueType.TypeRow = RegisterTypeForClass(ValueType);
			RegisterComponentClass();

			verse::entity* Parent = CreateNestedLevelParent();
			if (!Parent)
			{
				return;
			}
			verse::entity* AddedEntity = UE::SceneGraphUtil::CreateEntity(
				UE::SceneGraphUtil::FCreateEntityParams(TestContext->TestWorld.Get(), ValueType.Class).SetParentEntity(Parent));
			if (!TestNotNull(TEXT("An entity was added in the level."), AddedEntity))
			{
				return;
			}
			verse::transform_component* AddedComponent = FEntityAutomationAccess::CreateComponent<verse::transform_component>(AddedEntity);
			if (!TestNotNull(TEXT("A component was added in the level."), AddedComponent))
			{
				return;
			}
			const RowHandle EntityField = RegisterWorldField(*Parent, *AddedEntity);
			const RowHandle ComponentField = RegisterWorldField(*AddedEntity, *AddedComponent);
			for (const RowHandle FieldRow : { EntityField, ComponentField })
			{
				TestTrue(TEXT("The level field is a local declaration."), UE::EntityEditor::VerseFields::IsFieldDeclaredHere(*Storage, FieldRow));
				TestFalse(TEXT("New level fields have no authored read policy."), Provider->GetFieldAccessLevel(*Storage, FieldRow, EVerseAccessVerb::Read).IsSet());
				const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> DeclaringClassRow =
					ResolveFieldDeclaringClassVersePathRow(*Storage, FieldRow);
				TestTrue(TEXT("A level object has no declaring class scope."),
					DeclaringClassRow.HasValue() && DeclaringClassRow.GetValue() == InvalidRowHandle);
				ExpectRead(TEXT("Unset level field is visible from its module"), ModuleARow, FieldRow, EExpectedAccess::Allowed);
				ExpectRead(TEXT("Public default also allows another module"), ModuleBRow, FieldRow, EExpectedAccess::Allowed);
			}

			const FScopedExternalPackage RestoreEntityPackage(*AddedEntity, AddedEntity->GetExternalPackage());
			Parent->SetSaveOwnedEntitiesAsExternalFiles(true);
			UE::EntityOverrideHelpers::CreateExternalObjectPackage(Parent, AddedEntity, false);
			TestTrue(TEXT("The production OFPE helper externalized the local entity."), AddedEntity->IsPackageExternal());
			ExpectRead(TEXT("Production externalization preserves local entity visibility"), ModuleARow, EntityField, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Production externalization preserves component visibility"), ModuleARow, ComponentField, EExpectedAccess::Allowed);

			UPackage* SharedPackage = CreatePackage(*FString::Printf(TEXT("/SceneGraphTests/LevelShared%s"), *RunId));
			UPackage* ChildPackage = CreatePackage(*FString::Printf(TEXT("/SceneGraphTests/LevelChild%s"), *RunId));
			const FScopedExternalPackage ParentExternal(*Parent, SharedPackage);
			const FScopedExternalPackage EntityExternal(*AddedEntity, ChildPackage);
			const FScopedExternalPackage ComponentExternal(*AddedComponent, ChildPackage);
			ExpectRead(TEXT("Separately packaged local entity remains visible"), ModuleARow, EntityField, EExpectedAccess::Allowed);
			ExpectRead(TEXT("Component sharing its owner's package remains visible"), ModuleARow, ComponentField, EExpectedAccess::Allowed);
		});

		It("ReadsPrivateLevelFieldsFromDeclaringModule", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			UWorld* LevelWorld = CreateOtherWorld();
			if (!TestTrue(TEXT("The named test world has a real Verse path."), LevelWorld->GetVersePath().IsValid()))
			{
				return;
			}
			const FString WorldModulePath = FPaths::GetPath(LevelWorld->GetVersePath().ToString());
			const RowHandle WorldModuleRow = AddModuleRow(WorldModulePath, InvalidRowHandle);
			TestTrue(TEXT("The world's module is registered."), Storage->IsRowAvailable(WorldModuleRow));
			UEntityPrefab* ValuePrefab = CreateTestPrefab(TEXT("PrivateLevelValue"));
			if (!ValuePrefab)
			{
				return;
			}
			FRegisteredClass ValueType = RegisterClassInModule(*ValuePrefab, WorldModuleRow);
			ValueType.TypeRow = RegisterTypeForClass(ValueType);
			RegisterComponentClass();

			verse::entity* Parent = CreateNestedLevelParent(3, LevelWorld);
			if (!Parent)
			{
				return;
			}
			verse::entity* AddedEntity = UE::SceneGraphUtil::CreateEntity(
				UE::SceneGraphUtil::FCreateEntityParams(LevelWorld, ValueType.Class).SetParentEntity(Parent));
			if (!TestNotNull(TEXT("A local entity was created."), AddedEntity))
			{
				return;
			}
			verse::transform_component* AddedComponent = FEntityAutomationAccess::CreateComponent<verse::transform_component>(AddedEntity);
			if (!TestNotNull(TEXT("A local component was created."), AddedComponent))
			{
				return;
			}
			UE::SceneGraphAPI::EditOwningFieldAccessSpecifier(AddedEntity, FVerseAccessSpecifier(EVerseAccessLevel::Private));
			UE::SceneGraphAPI::EditOwningFieldAccessSpecifier(AddedComponent, FVerseAccessSpecifier(EVerseAccessLevel::Private));
			RowHandle EntityValueRow = InvalidRowHandle;
			RowHandle ComponentValueRow = InvalidRowHandle;
			const RowHandle EntityField = RegisterWorldField(*Parent, *AddedEntity, &EntityValueRow);
			const RowHandle ComponentField = RegisterWorldField(*AddedEntity, *AddedComponent, &ComponentValueRow);

			const RowHandle LevelScopeRow = AddEditingScope(
				WorldModulePath, AddObjectRow(*ALevelEntity::GetLevelEntityActor(Parent)->GetLevelEntity()));
			verse::entity* OtherParent = CreateNestedLevelParent(1);
			if (!OtherParent)
			{
				return;
			}
			const RowHandle OtherLevelRootRow = AddObjectRow(*ALevelEntity::GetLevelEntityActor(OtherParent)->GetLevelEntity());
			const RowHandle OtherLevelScopeRow = AddEditingScope(WorldModulePath, OtherLevelRootRow);
			const RowHandle OtherModuleScopeRow = AddEditingScope(ModuleBPath, OtherLevelRootRow);
			const RowHandle PrefabRootRow = AddObjectRow(*ValueType.Class->GetDefaultObject(false));
			const RowHandle PrefabScopeRow = AddEditingScope(ValueType.Path, PrefabRootRow);
			FEditingVerseScopeStack ScopeStack = *Storage->GetScopeData<FEditingVerseScopeStack>(LevelScopeRow);
			FEditingVerseScopeEntry& PrefabEntry = ScopeStack.Stack.AddDefaulted_GetRef();
			PrefabEntry.VersePath = ValueType.Path;
			PrefabEntry.RootRow = PrefabRootRow;
			Storage->SetScopeData<FEditingVerseScopeStack>(LevelScopeRow, MoveTemp(ScopeStack));
			const TPair<RowHandle, RowHandle> Fields[] = { { EntityField, EntityValueRow }, { ComponentField, ComponentValueRow } };
			for (const TPair<RowHandle, RowHandle>& Field : Fields)
			{
				const RowHandle FieldRow = Field.Key;
				const RowHandle ValueRow = Field.Value;
				TestTrue(TEXT("The private field is declared in the level."), UE::EntityEditor::VerseFields::IsFieldDeclaredHere(*Storage, FieldRow));
				const RowHandle LevelVerseRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, LevelScopeRow, ValueRow);
				TestEqual(TEXT("A level value resolves to the level's module with a prefab scope pushed."), LevelVerseRow, WorldModuleRow);
				ExpectRead(TEXT("The declaring level reads its private field"), LevelVerseRow, FieldRow, EExpectedAccess::Allowed);
				ExpectRead(TEXT("Another level in the same module reads the private field"),
					UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, OtherLevelScopeRow, ValueRow), FieldRow, EExpectedAccess::Allowed);
				ExpectRead(TEXT("A prefab in the same module reads the private level field"),
					UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, PrefabScopeRow, ValueRow), FieldRow, EExpectedAccess::Allowed);
				ExpectRead(TEXT("A scope in another module cannot read the private level field"),
					UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, OtherModuleScopeRow, ValueRow), FieldRow, EExpectedAccess::NotAllowed);
			}

			UE::SceneGraphAPI::EditOwningFieldAccessSpecifier(AddedEntity, FVerseAccessSpecifier(EVerseAccessLevel::Public));
			SetFieldReadAccess(EntityField, EVerseAccessLevel::Public);
			SetClassAccess(ValueType.VerseRow, EVerseAccessLevel::Private);
			SetSuperClassRow(ValueType.TypeRow, InvalidRowHandle);
			const FVerseAccessResult HiddenTypeResult = Provider->CanRead(*Storage,
				UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, LevelScopeRow, EntityValueRow), EntityField);
			ExpectNoVisibleType(TEXT("The level cannot expose an inaccessible type through a Public field."), HiddenTypeResult, EExpectedAccess::NotAllowed);
		});

		It("ReadsPushedPrefabPrivateFieldWhileEditingInPlace", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const FHierarchyHandle ObjectHierarchy = Storage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
			if (!TestTrue(TEXT("The editor object hierarchy is registered."), Storage->IsValidHierarchyHandle(ObjectHierarchy)))
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle PrefabRootRow = AddCdoObjectRow(Base);
			const RowHandle FieldRow = AddFieldWithValue(PrefabRootRow, *BaseCDO, ValueType, FName("EditInPlacePrivate"));
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Private);
			const RowHandle ValueRow = GetFieldValueRow(FieldRow);
			if (!TestTrue(TEXT("The private field has a value row."), Storage->IsRowAvailable(ValueRow)))
			{
				return;
			}
			Storage->SetParentRow(ObjectHierarchy, ValueRow, PrefabRootRow);

			verse::entity* Parent = CreateNestedLevelParent(1);
			if (!Parent)
			{
				return;
			}
			const RowHandle LevelRootRow = AddObjectRow(*ALevelEntity::GetLevelEntityActor(Parent)->GetLevelEntity());
			const RowHandle LevelValueRow = AddObjectRow(*Parent);
			Storage->SetParentRow(ObjectHierarchy, LevelValueRow, LevelRootRow);
			// The level sits in a module the prefab's private field does not admit, so only the pushed prefab entry can grant the read.
			const RowHandle LevelScopeRow = AddEditingScope(ModuleBPath, LevelRootRow);
			FEditingVerseScopeStack ScopeStack = *Storage->GetScopeData<FEditingVerseScopeStack>(LevelScopeRow);
			FEditingVerseScopeEntry& PrefabEntry = ScopeStack.Stack.AddDefaulted_GetRef();
			PrefabEntry.VersePath = Base.Path;
			PrefabEntry.RootRow = PrefabRootRow;
			Storage->SetScopeData<FEditingVerseScopeStack>(LevelScopeRow, MoveTemp(ScopeStack));

			const RowHandle PrefabVerseRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, LevelScopeRow, ValueRow);
			TestEqual(TEXT("A value under the pushed prefab resolves to the prefab's class."), PrefabVerseRow, Base.VerseRow);
			ExpectRead(TEXT("The pushed prefab reads its private field while edited in place"), PrefabVerseRow, FieldRow, EExpectedAccess::Allowed);
			TestEqual(TEXT("No query row selects the innermost scope."),
				UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, LevelScopeRow, InvalidRowHandle), Base.VerseRow);
			const RowHandle LevelVerseRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, LevelScopeRow, LevelValueRow);
			TestEqual(TEXT("A level value resolves to the level's module with a prefab scope pushed."), LevelVerseRow, ModuleBRow);
			ExpectRead(TEXT("The enclosing level cannot read the pushed prefab's private field"), LevelVerseRow, FieldRow, EExpectedAccess::NotAllowed);
		});

		It("ReachesNestedRowThroughAncestorsUpToItsScopeRoot", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const FHierarchyHandle ObjectHierarchy = Storage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
			if (!TestTrue(TEXT("The editor object hierarchy is registered."), Storage->IsValidHierarchyHandle(ObjectHierarchy)))
			{
				return;
			}

			// CanReachValueFieldFromScope allows every row unless access specifiers are enforced.
			IConsoleVariable* EnforceCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.EnforceAccessSpecifierVisibility"));
			if (!TestNotNull(TEXT("The access specifier enforcement CVar exists."), EnforceCVar))
			{
				return;
			}
			const int32 PreviousEnforcement = EnforceCVar->GetInt();
			EnforceCVar->Set(1, ECVF_SetByCode);
			UE::EntityEditor::AccessSpecifier::PublishAccessSpecifierEnforcement(*Storage);
			ON_SCOPE_EXIT
			{
				EnforceCVar->Set(PreviousEnforcement, ECVF_SetByCode);
				UE::EntityEditor::AccessSpecifier::PublishAccessSpecifierEnforcement(*Storage);
			};

			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}
			UObject* BaseCDO = GetClassDefaultObject(Base);
			UObject* UnrelatedCDO = GetClassDefaultObject(Unrelated);
			if (!TestNotNull(TEXT("The base class has a CDO."), BaseCDO) || !TestNotNull(TEXT("The unrelated class has a CDO."), UnrelatedCDO))
			{
				return;
			}

			// Unrelated's private field holds the prefab root, whose private field holds a value with a public field of its own.
			const RowHandle AboveOwnerRow = AddCdoObjectRow(Unrelated);
			const RowHandle AboveField = AddFieldWithValue(AboveOwnerRow, *UnrelatedCDO, ValueType, FName("ReachAbove"));
			SetFieldReadAccess(AboveField, EVerseAccessLevel::Private);
			const RowHandle AboveValueRow = GetFieldValueRow(AboveField);

			const RowHandle PrefabRootRow = AddCdoObjectRow(Base);
			UBaseVerseSubobject* OuterValue = nullptr;
			const RowHandle OuterField = AddFieldWithValue(PrefabRootRow, *BaseCDO, ValueType, FName("ReachOuter"), &OuterValue);
			SetFieldReadAccess(OuterField, EVerseAccessLevel::Private);
			const RowHandle OuterValueRow = GetFieldValueRow(OuterField);
			if (!TestNotNull(TEXT("The outer field has a value object."), OuterValue))
			{
				return;
			}
			const RowHandle InnerField = AddFieldWithValue(OuterValueRow, *OuterValue, ValueType, FName("ReachInner"));
			const RowHandle InnerValueRow = GetFieldValueRow(InnerField);
			if (!TestTrue(TEXT("Every field in the chain has a value row."),
				Storage->IsRowAvailable(AboveValueRow) && Storage->IsRowAvailable(OuterValueRow) && Storage->IsRowAvailable(InnerValueRow)))
			{
				return;
			}
			Storage->SetParentRow(ObjectHierarchy, AboveValueRow, AboveOwnerRow);
			Storage->SetParentRow(ObjectHierarchy, PrefabRootRow, AboveValueRow);
			Storage->SetParentRow(ObjectHierarchy, OuterValueRow, PrefabRootRow);
			Storage->SetParentRow(ObjectHierarchy, InnerValueRow, OuterValueRow);

			verse::entity* LevelParent = CreateNestedLevelParent(1);
			if (!LevelParent)
			{
				return;
			}
			const RowHandle LevelRootRow = AddObjectRow(*ALevelEntity::GetLevelEntityActor(LevelParent)->GetLevelEntity());
			// The prefab is edited in place inside a level from a module its private fields don't admit.
			const RowHandle InPlaceScopeRow = AddEditingScope(ModuleBPath, LevelRootRow);
			FEditingVerseScopeStack ScopeStack = *Storage->GetScopeData<FEditingVerseScopeStack>(InPlaceScopeRow);
			FEditingVerseScopeEntry& PrefabEntry = ScopeStack.Stack.AddDefaulted_GetRef();
			PrefabEntry.VersePath = Base.Path;
			PrefabEntry.RootRow = PrefabRootRow;
			Storage->SetScopeData<FEditingVerseScopeStack>(InPlaceScopeRow, MoveTemp(ScopeStack));
			// The same rows seen from that module, with no prefab scope pushed.
			const RowHandle ModuleScopeRow = AddEditingScope(ModuleBPath, PrefabRootRow);
			for (const RowHandle ScopeRow : { InPlaceScopeRow, ModuleScopeRow })
			{
				Storage->SetParentScope(ScopeRow, Storage->GetRootScope());
			}
			TestTrue(TEXT("Access specifiers are enforced for the test scopes."),
				UE::EntityEditor::AccessSpecifier::AreAccessSpecifiersEnforced(*Storage, InPlaceScopeRow));

			ExpectRead(TEXT("The prefab class reads its private field"), Base.VerseRow, OuterField, EExpectedAccess::Allowed);
			ExpectRead(TEXT("The other module cannot read the prefab's private field"), ModuleBRow, OuterField, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("The prefab class cannot read the unrelated class's private field"), Base.VerseRow, AboveField, EExpectedAccess::NotAllowed);

			using UE::EntityEditor::AccessSpecifier::EVisibleAs;
			const FVerseAccessDecision InPlaceDecision = UE::EntityEditor::AccessSpecifier::CanReachValueFieldFromScope(
				*Storage, InPlaceScopeRow, InnerValueRow, EVisibleAs::Supertype);
			TestTrue(TEXT("Ancestors below the pushed prefab root are checked as the prefab, and the walk stops at that root"), InPlaceDecision.bAllowed);

			const FVerseAccessDecision ModuleDecision = UE::EntityEditor::AccessSpecifier::CanReachValueFieldFromScope(
				*Storage, ModuleScopeRow, InnerValueRow, EVisibleAs::Supertype);
			TestFalse(TEXT("Ancestors are checked as the row's own scope, so a private ancestor hides the row"), ModuleDecision.bAllowed);
			TestEqual(TEXT("The denial names the hidden ancestor"), ModuleDecision.Denial.AncestorRow, OuterValueRow);

			const FVerseAccessDecision RootDecision = UE::EntityEditor::AccessSpecifier::CanReachValueFieldFromScope(
				*Storage, InPlaceScopeRow, PrefabRootRow, EVisibleAs::Supertype);
			TestTrue(TEXT("The editing scope root is reachable from its own scope"), RootDecision.bAllowed);
		});

		It("ReadsInternalFieldFromDeclaringLevel", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			UWorld* LevelWorld = CreateOtherWorld();
			if (!TestTrue(TEXT("The named test world has a real Verse path."), LevelWorld->GetVersePath().IsValid()))
			{
				return;
			}
			const FString WorldModulePath = FPaths::GetPath(LevelWorld->GetVersePath().ToString());
			const RowHandle WorldModuleRow = AddModuleRow(WorldModulePath, InvalidRowHandle);
			TestTrue(TEXT("The world's module is registered."), Storage->IsRowAvailable(WorldModuleRow));
			RegisterComponentClass();
			verse::entity* Owner = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(LevelWorld));
			if (!TestNotNull(TEXT("The named world contains a local entity."), Owner))
			{
				return;
			}
			verse::transform_component* Component = FEntityAutomationAccess::CreateComponent<verse::transform_component>(Owner);
			if (!TestNotNull(TEXT("The local entity contains a component."), Component))
			{
				return;
			}
			UE::SceneGraphAPI::EditOwningFieldAccessSpecifier(Component, FVerseAccessSpecifier(EVerseAccessLevel::Internal));
			RowHandle ValueRow = InvalidRowHandle;
			const RowHandle FieldRow = RegisterWorldField(*Owner, *Component, &ValueRow);
			TestTrue(TEXT("The Internal field is declared in the named world."), UE::EntityEditor::VerseFields::IsFieldDeclaredHere(*Storage, FieldRow));
			const RowHandle LevelRootRow = AddObjectRow(*ALevelEntity::GetLevelEntityActor(Owner)->GetLevelEntity());
			const RowHandle LevelScopeRow = AddEditingScope(WorldModulePath, LevelRootRow);
			const RowHandle LevelVerseRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, LevelScopeRow, ValueRow);
			TestEqual(TEXT("The level scope resolves to the world's module row."), LevelVerseRow, WorldModuleRow);
			ExpectRead(TEXT("The declaring level reads its Internal field"), LevelVerseRow, FieldRow, EExpectedAccess::Allowed);
		});

		struct FLevelFieldAccessCase
		{
			const TCHAR* Name;
			EVerseAccessLevel Access;
			EExpectedAccess ModuleAResult;
			EExpectedAccess ModuleBResult;
		};
		const FLevelFieldAccessCase LevelAccessCases[] =
		{
			{ TEXT("DeniesPrivatePrefabFieldsInLevel"), EVerseAccessLevel::Private, EExpectedAccess::NotAllowed, EExpectedAccess::NotAllowed },
			// A level is not a subclass of the prefab, so not even the prefab's own module can read a protected field there.
			{ TEXT("DeniesProtectedPrefabFieldsInLevel"), EVerseAccessLevel::Protected, EExpectedAccess::NotAllowed, EExpectedAccess::NotAllowed },
			{ TEXT("AllowsInternalPrefabFieldsFromLevelModule"), EVerseAccessLevel::Internal, EExpectedAccess::Allowed, EExpectedAccess::NotAllowed },
		};
		for (const FLevelFieldAccessCase& AccessCase : LevelAccessCases)
		{
			It(AccessCase.Name, [this, AccessCase]()
			{
				if (!RequireReady())
				{
					return;
				}
				UEntityPrefab* OwnerPrefab = CreateTestPrefab(TEXT("LevelInheritedOwner"));
				UEntityPrefab* ValuePrefab = CreateTestPrefab(TEXT("LevelInheritedValue"));
				if (!OwnerPrefab || !ValuePrefab)
				{
					return;
				}
				FRegisteredClass OwnerType = RegisterClassInModule(*OwnerPrefab, ModuleARow);
				FRegisteredClass ValueType = RegisterClassInModule(*ValuePrefab, ModuleARow);
				ValueType.TypeRow = RegisterTypeForClass(ValueType);
				RegisterComponentClass();

				verse::entity* OwnerCDO = CastChecked<verse::entity>(GetClassDefaultObject(OwnerType));
				verse::entity* DeclaredEntity = FEntityAutomationAccess::CreateEntity(OwnerCDO, ValueType.Class);
				verse::transform_component* DeclaredComponent = FEntityAutomationAccess::CreateComponent<verse::transform_component>(OwnerCDO);
				if (!TestNotNull(TEXT("Prefab has a declared entity."), DeclaredEntity) ||
					!TestNotNull(TEXT("Prefab has a declared component."), DeclaredComponent))
				{
					return;
				}
				UE::SceneGraphAPI::EditOwningFieldAccessSpecifier(DeclaredEntity, FVerseAccessSpecifier(AccessCase.Access));
				UE::SceneGraphAPI::EditOwningFieldAccessSpecifier(DeclaredComponent, FVerseAccessSpecifier(AccessCase.Access));

				verse::entity* Parent = CreateNestedLevelParent();
				if (!Parent)
				{
					return;
				}
				verse::entity* Instance = UE::SceneGraphUtil::CreateEntity(
					UE::SceneGraphUtil::FCreateEntityParams(TestContext->TestWorld.Get(), OwnerType.Class).SetParentEntity(Parent));
				if (!TestNotNull(TEXT("The prefab was placed in the level."), Instance))
				{
					return;
				}
				verse::entity* InheritedEntity = FindObject<verse::entity>(Instance, *DeclaredEntity->GetName());
				verse::transform_component* InheritedComponent = Instance->GetComponentByType<verse::transform_component>();
				if (!TestNotNull(TEXT("Placed prefab contains its entity field."), InheritedEntity) ||
					!TestNotNull(TEXT("Placed prefab contains its component field."), InheritedComponent))
				{
					return;
				}
				TestEqual(TEXT("Placed entity inherits the prefab declaration."), InheritedEntity->GetArchetype(), static_cast<UObject*>(DeclaredEntity));
				TestEqual(TEXT("Placed component inherits the prefab declaration."), InheritedComponent->GetArchetype(), static_cast<UObject*>(DeclaredComponent));
				RowHandle EntityValueRow = InvalidRowHandle;
				RowHandle ComponentValueRow = InvalidRowHandle;
				const RowHandle EntityField = RegisterWorldField(*Instance, *InheritedEntity, &EntityValueRow);
				const RowHandle ComponentField = RegisterWorldField(*Instance, *InheritedComponent, &ComponentValueRow);
				const RowHandle LevelScopeRow = AddEditingScope(
					ModuleAPath, AddObjectRow(*ALevelEntity::GetLevelEntityActor(Parent)->GetLevelEntity()));
				const TPair<RowHandle, RowHandle> Fields[] = { { EntityField, EntityValueRow }, { ComponentField, ComponentValueRow } };
				for (const TPair<RowHandle, RowHandle>& Field : Fields)
				{
					const RowHandle FieldRow = Field.Key;
					TestFalse(TEXT("Placed prefab field is inherited."), UE::EntityEditor::VerseFields::IsFieldDeclaredHere(*Storage, FieldRow));
					TestFalse(TEXT("Inherited field has no local access column."), HasAuthoredFieldReadAccess(FieldRow));
					const TOptional<EVerseAccessLevel> Access = Provider->GetFieldAccessLevel(*Storage, FieldRow, EVerseAccessVerb::Read);
					TestTrue(TEXT("Original prefab policy is resolved."), Access.IsSet() && Access.GetValue() == AccessCase.Access);
					ExpectRead(TEXT("Level module observes original prefab permission"), ModuleARow, FieldRow, AccessCase.ModuleAResult);
					ExpectRead(TEXT("Other level module observes original prefab permission"), ModuleBRow, FieldRow, AccessCase.ModuleBResult);
					ExpectRead(TEXT("Selecting the level root preserves the prefab as declaring class"),
						UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, LevelScopeRow, Field.Value), FieldRow, AccessCase.ModuleAResult);
				}

				UPackage* SharedPackage = CreatePackage(*FString::Printf(TEXT("/SceneGraphTests/PrefabShared%s"), *RunId));
				UPackage* SeparatePackage = CreatePackage(*FString::Printf(TEXT("/SceneGraphTests/PrefabSeparate%s"), *RunId));
				const FScopedExternalPackage ParentExternal(*Parent, SharedPackage);
				const FScopedExternalPackage InstanceExternal(*Instance, SharedPackage);
				const FScopedExternalPackage EntityExternal(*InheritedEntity, SeparatePackage);
				const FScopedExternalPackage ComponentExternal(*InheritedComponent, SharedPackage);
				for (const RowHandle FieldRow : { EntityField, ComponentField })
				{
					ExpectRead(TEXT("External packaging preserves original module permission"), ModuleARow, FieldRow, AccessCase.ModuleAResult);
					ExpectRead(TEXT("External packaging preserves other module permission"), ModuleBRow, FieldRow, AccessCase.ModuleBResult);
				}
			});
		}

		It("AllowsReadingInternalFieldPastedIntoSameLevel", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			UWorld* LevelWorld = CreateOtherWorld();
			if (!TestTrue(TEXT("The named test world has a real Verse path."), LevelWorld->GetVersePath().IsValid()))
			{
				return;
			}
			const FString WorldModulePath = FPaths::GetPath(LevelWorld->GetVersePath().ToString());
			const RowHandle WorldModuleRow = AddModuleRow(WorldModulePath, InvalidRowHandle);
			TestTrue(TEXT("The world's module is registered."), Storage->IsRowAvailable(WorldModuleRow));
			UEntityPrefab* OwnerPrefab = CreateTestPrefab(TEXT("CopiedFieldOwner"));
			UEntityPrefab* ValuePrefab = CreateTestPrefab(TEXT("CopiedFieldValue"));
			if (!OwnerPrefab || !ValuePrefab)
			{
				return;
			}
			FRegisteredClass OwnerType = RegisterClassInModule(*OwnerPrefab, ModuleARow);
			FRegisteredClass ValueType = RegisterClassInModule(*ValuePrefab, ModuleARow);
			ValueType.TypeRow = RegisterTypeForClass(ValueType);
			verse::entity* OwnerCDO = CastChecked<verse::entity>(GetClassDefaultObject(OwnerType));
			verse::entity* DeclaredEntity = FEntityAutomationAccess::CreateEntity(OwnerCDO, ValueType.Class);
			if (!TestNotNull(TEXT("Prefab has a source entity."), DeclaredEntity))
			{
				return;
			}
			UE::SceneGraphAPI::EditOwningFieldAccessSpecifier(DeclaredEntity, FVerseAccessSpecifier(EVerseAccessLevel::Internal));

			verse::entity* Parent = CreateNestedLevelParent(3, LevelWorld);
			if (!Parent)
			{
				return;
			}
			verse::entity* Instance = UE::SceneGraphUtil::CreateEntity(
				UE::SceneGraphUtil::FCreateEntityParams(LevelWorld, OwnerType.Class).SetParentEntity(Parent));
			if (!TestNotNull(TEXT("The source prefab was placed in the level."), Instance))
			{
				return;
			}
			verse::entity* SourceEntity = FindObject<verse::entity>(Instance, *DeclaredEntity->GetName());
			if (!TestNotNull(TEXT("Placed prefab contains the source entity."), SourceEntity))
			{
				return;
			}
			const RowHandle SourceField = RegisterWorldField(*Instance, *SourceEntity);
			ExpectRead(TEXT("The source field is readable before copying"), ModuleARow, SourceField, EExpectedAccess::Allowed);

			UEntityElementWorldInterface* WorldInterface = GetMutableDefault<UEntityElementWorldInterface>();
			const FTypedElementHandle SourceHandle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(SourceEntity, true);
			FStringOutputDevice CopyText;
			WorldInterface->CopyElements(MakeArrayView(&SourceHandle, 1), CopyText);
			TSharedPtr<FWorldElementPasteImporter> Importer = WorldInterface->GetPasteImporter();
			if (!TestTrue(TEXT("Entity copy produced text and a paste importer."), !CopyText.IsEmpty() && Importer.IsValid()))
			{
				return;
			}
			FWorldElementPasteImporter::FContext PasteContext;
			PasteContext.World = LevelWorld;
			PasteContext.PasteUnder = UE::EntityTypedElementSupport::AcquireTypedElementHandle(Parent, true);
			PasteContext.Text = FStringView(CopyText);
			Importer->Import(PasteContext);
			const TArray<FTypedElementHandle> ImportedElements = Importer->GetImportedElements();
			if (!TestEqual(TEXT("One entity was pasted into the level."), ImportedElements.Num(), 1))
			{
				return;
			}
			if (!TestTrue(TEXT("Paste returns an entity handle."), UE::EntityTypedElementSupport::IsEntityHandle(ImportedElements[0])))
			{
				return;
			}
			verse::entity* CopiedEntity = UE::EntityTypedElementSupport::GetEntity(ImportedElements[0]);
			if (!TestNotNull(TEXT("Paste returns an entity."), CopiedEntity) ||
				!TestNotNull(TEXT("Pasted entity has a level parent."), CopiedEntity->GetParentNative()))
			{
				return;
			}
			TestEqual(TEXT("Copy belongs to the named level world."), CopiedEntity->GetWorld(), LevelWorld);
			const TOptional<EVerseAccessLevel> PastedAccess = UE::AccessSpecifier::GetOwningFieldAccessSpecifier(CopiedEntity).GetAccess();
			AddInfo(FString::Printf(TEXT("Pasted field serialized access: %s."),
				PastedAccess.IsSet() ? *LexToString(PastedAccess.GetValue()) : TEXT("unset")));
			RowHandle ValueRow = InvalidRowHandle;
			const RowHandle FieldRow = RegisterWorldField(*CopiedEntity->GetParentNative(), *CopiedEntity, &ValueRow);
			TestTrue(TEXT("Pasting the copy creates a local declaration."), UE::EntityEditor::VerseFields::IsFieldDeclaredHere(*Storage, FieldRow));
			const RowHandle LevelScopeRow = AddEditingScope(
				WorldModulePath, AddObjectRow(*ALevelEntity::GetLevelEntityActor(Parent)->GetLevelEntity()));
			const FVerseAccessResult Result = Provider->CanRead(*Storage,
				UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, LevelScopeRow, ValueRow), FieldRow);
			const RowHandle DeclaringClassRow = ResolveFieldDeclaringClassVersePathRow(*Storage, FieldRow).GetValueOr(FTedsRowHandle{});
			AddInfo(FString::Printf(TEXT("Pasted field access allowed: %d; declaring class row: %llu (invalid=%llu)."),
				IsAllowed(Result) ? 1 : 0, static_cast<uint64>(DeclaringClassRow), static_cast<uint64>(InvalidRowHandle)));
			TestTrue(TEXT("The level can still read the field after pasting"), IsAllowed(Result));
		});

		It("PreservesVprMemberAccessWithoutVisibleType", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const FString MemberPath = ValueType.Path + TEXT("/SyntheticMember");
			const RowHandle MemberRow = AddPathRow(EVersePathKind::Field, MemberPath, ValueType.VerseRow);
			SetPathReadAccess(MemberRow, EVerseAccessLevel::Internal);

			ExpectReadNoVisibleType(TEXT("VPR member allows declaring module"), Base.VerseRow, MemberRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("VPR member denies sibling module"), Derived.VerseRow, MemberRow, EExpectedAccess::NotAllowed);
		});

		It("PreservesVprClassReadAndConstructionAccess", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			SetClassAccess(ValueType.VerseRow, EVerseAccessLevel::Public, EVerseAccessLevel::Internal);
			ExpectReadNoVisibleType(TEXT("VPR class read remains public"), Derived.VerseRow, ValueType.VerseRow, EExpectedAccess::Allowed);
			ExpectConstructNoVisibleType(TEXT("VPR class construction allows declaring module"), Base.VerseRow, ValueType.VerseRow, EExpectedAccess::Allowed);
			ExpectConstructNoVisibleType(TEXT("VPR class construction denies sibling module"), Derived.VerseRow, ValueType.VerseRow, EExpectedAccess::NotAllowed);
			const RowHandle BaseScopeRow = AddEditingScope(Base.Path, AddCdoObjectRow(Base));
			const RowHandle DerivedScopeRow = AddEditingScope(Derived.Path, AddCdoObjectRow(Derived));
			const RowHandle BaseScopeVerseRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, BaseScopeRow);
			const RowHandle DerivedScopeVerseRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, DerivedScopeRow);
			TestEqual(TEXT("The base editing scope resolves to its class row."), BaseScopeVerseRow, Base.VerseRow);
			TestEqual(TEXT("The derived editing scope resolves to its class row."), DerivedScopeVerseRow, Derived.VerseRow);
			ExpectReadNoVisibleType(TEXT("Editing scope preserves public VPR class read"), DerivedScopeVerseRow, ValueType.VerseRow, EExpectedAccess::Allowed);
			ExpectConstructNoVisibleType(TEXT("Editing scope permits construction from the declaring module"), BaseScopeVerseRow, ValueType.VerseRow, EExpectedAccess::Allowed);
			ExpectConstructNoVisibleType(TEXT("Editing scope denies construction from a sibling module"), DerivedScopeVerseRow, ValueType.VerseRow, EExpectedAccess::NotAllowed);
		});

		It("ScopedVprMemberAllowsDeclaringModuleAndGrantees", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const RowHandle ModuleCRow = AddModuleRow(MakeSyntheticPath(TEXT("module_c")), DomainRow);

			const RowHandle MemberRow = AddPathRow(EVersePathKind::Field, ValueType.Path + TEXT("/ScopedMember"), ValueType.VerseRow);
			StagePathAccess(MemberRow, EVersePathAccessSetting::Read,
				FVerseAccessSpecifier(EVerseAccessLevel::Scoped, {GetVersePathStringForRow(*Storage, ModuleBRow).GetValueOr(FString())}));

			ExpectReadNoVisibleType(TEXT("Scoped member allows declaring module"), Base.VerseRow, MemberRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("Scoped member allows child of declaring module"), ModuleAChildRow, MemberRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("Scoped member allows granted module"), Derived.VerseRow, MemberRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("Scoped member denies ungranted module"), ModuleCRow, MemberRow, EExpectedAccess::NotAllowed);
		});

		It("ScopedVprMemberWithNoGrantsActsAsInternal", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const RowHandle MemberRow = AddPathRow(EVersePathKind::Field, ValueType.Path + TEXT("/UngrantedScopedMember"), ValueType.VerseRow);
			SetPathReadAccess(MemberRow, EVerseAccessLevel::Scoped);

			ExpectReadNoVisibleType(TEXT("Ungranted scoped member allows declaring module"), Base.VerseRow, MemberRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("Ungranted scoped member denies sibling module"), Derived.VerseRow, MemberRow, EExpectedAccess::NotAllowed);
		});

		It("ProtectedVprMemberAllowsDeclaringClassAndSubclasses", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const RowHandle MemberRow = AddPathRow(EVersePathKind::Field, Base.Path + TEXT("/ProtectedMember"), Base.VerseRow);
			SetPathReadAccess(MemberRow, EVerseAccessLevel::Protected);
			const RowHandle DerivedFunctionRow = AddPathRow(EVersePathKind::Function, Derived.Path + TEXT("/ReadsProtectedMember"), Derived.VerseRow);

			ExpectReadNoVisibleType(TEXT("Protected member allows its declaring class"), Base.VerseRow, MemberRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("Protected member allows a subclass in another module"),
				Derived.VerseRow, MemberRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("Protected member allows a scope nested in a subclass"),
				DerivedFunctionRow, MemberRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("Protected member denies an unrelated class"), Unrelated.VerseRow, MemberRow, EExpectedAccess::NotAllowed);
			ExpectReadNoVisibleType(TEXT("Protected member denies another class in the declaring module"),
				ValueType.VerseRow, MemberRow, EExpectedAccess::NotAllowed);
			ExpectReadNoVisibleType(TEXT("Protected member denies the declaring module"), ModuleARow, MemberRow, EExpectedAccess::NotAllowed);
			TestTrue(TEXT("A protected member hidden from an unrelated class is an AccessLevel denial."),
				IsDenied(Provider->CanRead(*Storage, Unrelated.VerseRow, MemberRow), EVerseAccessDenial::AccessLevel));
		});

		It("ProtectedVprInterfaceMemberAllowsImplementingClass", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const RowHandle InterfaceRow = AddPathRow(EVersePathKind::Interface, MakeSyntheticPath(TEXT("module_a/ProtectedInterface")), ModuleARow);
			SetClassAccess(InterfaceRow, EVerseAccessLevel::Public);
			const RowHandle MemberRow =
				AddPathRow(EVersePathKind::Field, MakeSyntheticPath(TEXT("module_a/ProtectedInterface/ProtectedMember")), InterfaceRow);
			SetPathReadAccess(MemberRow, EVerseAccessLevel::Protected);
			// Derived lives in another module, so only the implements edge can grant this.
			AddVersePathImplementsForTesting(*Storage, Derived.VerseRow, InterfaceRow);

			ExpectReadNoVisibleType(TEXT("Protected interface member allows the interface"), InterfaceRow, MemberRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("Protected interface member allows an implementing class"),
				Derived.VerseRow, MemberRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("Protected interface member denies a class that doesn't implement it"),
				Unrelated.VerseRow, MemberRow, EExpectedAccess::NotAllowed);
			ExpectReadNoVisibleType(TEXT("Protected interface member denies another class in the interface's module"),
				ValueType.VerseRow, MemberRow, EExpectedAccess::NotAllowed);
		});

		It("ProtectedVprInterfaceMemberAllowsSubclassOfImplementingClass", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const RowHandle InterfaceRow = AddPathRow(EVersePathKind::Interface, MakeSyntheticPath(TEXT("module_a/InheritedInterface")), ModuleARow);
			SetClassAccess(InterfaceRow, EVerseAccessLevel::Public);
			const RowHandle MemberRow =
				AddPathRow(EVersePathKind::Field, MakeSyntheticPath(TEXT("module_a/InheritedInterface/ProtectedMember")), InterfaceRow);
			SetPathReadAccess(MemberRow, EVerseAccessLevel::Protected);
			// Only Base implements the interface, so Derived can only reach it through its superclass.
			AddVersePathImplementsForTesting(*Storage, Base.VerseRow, InterfaceRow);

			ExpectReadNoVisibleType(TEXT("Protected interface member allows the implementing class"), Base.VerseRow, MemberRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("Protected interface member allows a subclass of the implementing class"),
				Derived.VerseRow, MemberRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("Protected interface member denies a class that doesn't implement it"),
				Unrelated.VerseRow, MemberRow, EExpectedAccess::NotAllowed);
		});

		It("ProtectedVprInterfaceMemberAllowsClassImplementingAnExtendingInterface", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const RowHandle ParentInterfaceRow = AddPathRow(EVersePathKind::Interface, MakeSyntheticPath(TEXT("module_a/ParentInterface")), ModuleARow);
			SetClassAccess(ParentInterfaceRow, EVerseAccessLevel::Public);
			const RowHandle MemberRow =
				AddPathRow(EVersePathKind::Field, MakeSyntheticPath(TEXT("module_a/ParentInterface/ProtectedMember")), ParentInterfaceRow);
			SetPathReadAccess(MemberRow, EVerseAccessLevel::Protected);
			const RowHandle ChildInterfaceRow = AddPathRow(EVersePathKind::Interface, MakeSyntheticPath(TEXT("module_b/ChildInterface")), ModuleBRow);
			SetClassAccess(ChildInterfaceRow, EVerseAccessLevel::Public);
			AddVersePathImplementsForTesting(*Storage, ChildInterfaceRow, ParentInterfaceRow);
			// Derived only implements the child, so it can only reach the parent through the child.
			AddVersePathImplementsForTesting(*Storage, Derived.VerseRow, ChildInterfaceRow);

			ExpectReadNoVisibleType(TEXT("Protected interface member allows an interface that extends it"),
				ChildInterfaceRow, MemberRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("Protected interface member allows a class that implements an extending interface"),
				Derived.VerseRow, MemberRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("Protected interface member denies the superclass of an implementing class"),
				Base.VerseRow, MemberRow, EExpectedAccess::NotAllowed);
			ExpectReadNoVisibleType(TEXT("Protected interface member denies a class that doesn't implement it"),
				Unrelated.VerseRow, MemberRow, EExpectedAccess::NotAllowed);
		});

		It("VprModuleAtADomainPathShowsItsContentToItself", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const RowHandle RootRow = GetVersePathRootRow(*Storage).GetValueOr(FTedsRowHandle{});
			TestTrue(TEXT("Expected the Verse path root to be registered."), RootRow != InvalidRowHandle);
			if (RootRow == InvalidRowHandle)
			{
				return;
			}

			// Its own domain, since the fixture has already mapped the synthetic one
			const FString ModulePath = FString::Printf(TEXT("/accessprovidertestsselfscoped%s.com"), *RunId);
			const RowHandle ModuleRow = AddPathRow(EVersePathKind::Module, ModulePath, RootRow);
			const RowHandle ReaderRow = AddPathRow(EVersePathKind::Class, ModulePath + TEXT("/reader"), ModuleRow);
			const RowHandle TargetRow = AddPathRow(EVersePathKind::Class, ModulePath + TEXT("/target"), ModuleRow);
			SetClassAccess(ReaderRow, EVerseAccessLevel::Public);
			SetClassAccess(TargetRow, EVerseAccessLevel::Public);
			SetPathReadAccess(ModuleRow, EVerseAccessLevel::Public);
			ExpectReadNoVisibleType(TEXT("Public module at a domain path shows a class to its sibling"), ReaderRow, TargetRow, EExpectedAccess::Allowed);

			SetPathReadAccess(ModuleRow, EVerseAccessLevel::Internal);
			ExpectReadNoVisibleType(TEXT("Internal module at a domain path shows a class to its sibling"), ReaderRow, TargetRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("Internal module at a domain path hides a class from another module"), ModuleBRow, TargetRow, EExpectedAccess::NotAllowed);

			StagePathAccess(ModuleRow, EVersePathAccessSetting::Read, FVerseAccessSpecifier(EVerseAccessLevel::Scoped, {ModulePath}));

			ExpectReadNoVisibleType(TEXT("Self-scoped module at a domain path shows a class to its sibling"), ReaderRow, TargetRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("Self-scoped module at a domain path hides a class from another module"), ModuleBRow, TargetRow, EExpectedAccess::NotAllowed);
		});

		It("EditorIgnoreAccessSpecifiersVprMemberIsReadableFromEveryScope", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const RowHandle EditorIgnoreAccessSpecifiersRow =
				AddPathRow(EVersePathKind::Field, ValueType.Path + TEXT("/EditorIgnoreAccessSpecifiersMember"), ValueType.VerseRow);
			const RowHandle PrivateRow = AddPathRow(EVersePathKind::Field, ValueType.Path + TEXT("/PrivateMember"), ValueType.VerseRow);
			SetPathReadAccess(EditorIgnoreAccessSpecifiersRow, EVerseAccessLevel::Private);
			SetPathReadAccess(PrivateRow, EVerseAccessLevel::Private);
			SetVersePathFlagForTesting(*Storage, EditorIgnoreAccessSpecifiersRow, EVersePathFlag::IgnoreAccessSpecifiers, /*bSet=*/ true);

			ExpectReadNoVisibleType(TEXT("EditorIgnoreAccessSpecifiers private member is readable from its declaring module"), Base.VerseRow, EditorIgnoreAccessSpecifiersRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("EditorIgnoreAccessSpecifiers private member is readable from a sibling module"), Derived.VerseRow, EditorIgnoreAccessSpecifiersRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("Untagged private member stays hidden from a sibling module"), Derived.VerseRow, PrivateRow, EExpectedAccess::NotAllowed);
			ExpectReadNoVisibleType(TEXT("Untagged private member stays hidden from its declaring module"), Base.VerseRow, PrivateRow, EExpectedAccess::NotAllowed);
		});

		It("EditorIgnoreAccessSpecifiersVprMemberStillRequiresReadableEnclosingDefinitions", [this]()
		{
			if (!RequireReady())
			{
				return;
			}

			const RowHandle HiddenModuleRow = AddModuleRow(MakeSyntheticPath(TEXT("module_a/hidden")), ModuleARow);
			SetPathReadAccess(HiddenModuleRow, EVerseAccessLevel::Internal);
			const RowHandle ClassRow = AddPathRow(EVersePathKind::Class, MakeSyntheticPath(TEXT("module_a/hidden/HiddenClass")), HiddenModuleRow);
			SetClassAccess(ClassRow, EVerseAccessLevel::Public, EVerseAccessLevel::Public);
			const RowHandle MemberRow = AddPathRow(
				EVersePathKind::Field, MakeSyntheticPath(TEXT("module_a/hidden/HiddenClass/EditorIgnoreAccessSpecifiersMember")), ClassRow);
			SetPathReadAccess(MemberRow, EVerseAccessLevel::Private);
			SetVersePathFlagForTesting(*Storage, MemberRow, EVersePathFlag::IgnoreAccessSpecifiers, /*bSet=*/ true);

			ExpectReadNoVisibleType(TEXT("EditorIgnoreAccessSpecifiers member behind an internal module is hidden from outside it"), ModuleBRow, MemberRow, EExpectedAccess::NotAllowed);
			ExpectReadNoVisibleType(TEXT("EditorIgnoreAccessSpecifiers member behind an internal module is readable where the module is"), ModuleARow, MemberRow, EExpectedAccess::Allowed);
		});

		It("EditorIgnoreAccessSpecifiersVprMemberWaivesEpicInternal", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			// EpicInternal is only a legal access level under an Epic-internal module, so the members live on a class there.
			UEntityPrefab* EpicPrefab = CreateTestPrefab(TEXT("EditorIgnoreEpicInternalOwner"));
			if (!TestNotNull(TEXT("Expected the epic-internal owner prefab to be valid."), EpicPrefab))
			{
				return;
			}
			const FRegisteredClass EpicClass = RegisterClassInModule(*EpicPrefab, EpicModuleRow);

			const RowHandle MemberRow =
				AddPathRow(EVersePathKind::Field, EpicClass.Path + TEXT("/EpicInternalEditorIgnoreAccessSpecifiersMember"), EpicClass.VerseRow);
			const RowHandle EpicInternalRow = AddPathRow(EVersePathKind::Field, EpicClass.Path + TEXT("/EpicInternalMember"), EpicClass.VerseRow);
			SetPathReadAccess(MemberRow, EVerseAccessLevel::EpicInternal);
			SetPathReadAccess(EpicInternalRow, EVerseAccessLevel::EpicInternal);
			SetVersePathFlagForTesting(*Storage, MemberRow, EVersePathFlag::IgnoreAccessSpecifiers, /*bSet=*/ true);

			ExpectReadNoVisibleType(TEXT("EditorIgnoreAccessSpecifiers epic_internal member is readable outside Epic domains"), Derived.VerseRow, MemberRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("EditorIgnoreAccessSpecifiers epic_internal member is readable from an Epic domain"), EpicModuleRow, MemberRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("Untagged epic_internal member stays hidden outside Epic domains"), Derived.VerseRow, EpicInternalRow, EExpectedAccess::NotAllowed);
		});

		It("ScopedVprClassConstructionAllowsDeclaringModule", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const RowHandle ModuleCRow = AddModuleRow(MakeSyntheticPath(TEXT("module_c")), DomainRow);

			SetClassAccess(ValueType.VerseRow, EVerseAccessLevel::Public, EVerseAccessLevel::Scoped);
			TestFalse(TEXT("Expected the construction grant to apply."),
				ReplaceVersePathAccessGrant(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Construct, InvalidRowHandle, ModuleCRow)
					.HasError());

			ExpectConstructNoVisibleType(TEXT("Scoped construction allows declaring module"), Base.VerseRow, ValueType.VerseRow, EExpectedAccess::Allowed);
			ExpectConstructNoVisibleType(TEXT("Scoped construction allows granted module"), ModuleCRow, ValueType.VerseRow, EExpectedAccess::Allowed);
			ExpectConstructNoVisibleType(TEXT("Scoped construction denies ungranted sibling"), Derived.VerseRow, ValueType.VerseRow, EExpectedAccess::NotAllowed);
		});

		It("RequiresEveryEnclosingModuleToBeReadable", [this]()
		{
			if (!RequireReady())
			{
				return;
			}

			// module_a/prefabs/blocks/BlockClass, the shape of UE-399141 once Prefabs was made public
			const RowHandle PrefabsRow = AddModuleRow(MakeSyntheticPath(TEXT("module_a/prefabs")), ModuleARow);
			const RowHandle BlocksRow = AddModuleRow(MakeSyntheticPath(TEXT("module_a/prefabs/blocks")), PrefabsRow);
			const RowHandle PrefabsSiblingRow = AddModuleRow(MakeSyntheticPath(TEXT("module_a/prefabs/other")), PrefabsRow);
			const RowHandle ClassRow = AddPathRow(EVersePathKind::Class, MakeSyntheticPath(TEXT("module_a/prefabs/blocks/BlockClass")), BlocksRow);
			SetClassAccess(ClassRow, EVerseAccessLevel::Public, EVerseAccessLevel::Public);
			SetPathReadAccess(BlocksRow, EVerseAccessLevel::Internal);

			ExpectReadNoVisibleType(TEXT("Internal enclosing module hides a public class from an unrelated module"), ModuleBRow, ClassRow, EExpectedAccess::NotAllowed);
			ExpectReadNoVisibleType(TEXT("Internal enclosing module hides a public class from the module two levels up"), ModuleARow, ClassRow, EExpectedAccess::NotAllowed);
			ExpectConstructNoVisibleType(TEXT("Construction is capped by the hidden enclosing module"), ModuleARow, ClassRow, EExpectedAccess::NotAllowed);
			ExpectReadNoVisibleType(TEXT("A module inside the internal module's parent can read through it"), PrefabsSiblingRow, ClassRow, EExpectedAccess::Allowed);
			ExpectConstructNoVisibleType(TEXT("A module inside the internal module's parent can construct through it"), PrefabsSiblingRow, ClassRow, EExpectedAccess::Allowed);
			ExpectReadNoVisibleType(TEXT("The internal module itself can read its class"), BlocksRow, ClassRow, EExpectedAccess::Allowed);

			SetPathReadAccess(BlocksRow, EVerseAccessLevel::Public);
			ExpectReadNoVisibleType(TEXT("Making every enclosing module public exposes the class"), ModuleBRow, ClassRow, EExpectedAccess::Allowed);
			ExpectConstructNoVisibleType(TEXT("Making every enclosing module public allows construction"), ModuleBRow, ClassRow, EExpectedAccess::Allowed);

			SetPathReadAccess(PrefabsRow, EVerseAccessLevel::Internal);
			ExpectReadNoVisibleType(TEXT("An internal module further up still hides the class from outside"), ModuleBRow, ClassRow, EExpectedAccess::NotAllowed);
			ExpectReadNoVisibleType(TEXT("An internal module further up still allows its parent module"), ModuleARow, ClassRow, EExpectedAccess::Allowed);
		});

		It("TreatsEnclosingRowWithoutReadAccessAsInternal", [this]()
		{
			if (!RequireReady())
			{
				return;
			}

			// A nested Domain row has no read access, so it reads as Internal.
			const RowHandle NoReadAccessRow = AddPathRow(EVersePathKind::Domain, MakeSyntheticPath(TEXT("module_a/uncompiled")), ModuleARow);
			const RowHandle ClassRow =
				AddPathRow(EVersePathKind::Class, MakeSyntheticPath(TEXT("module_a/uncompiled/EnclosedClass")), NoReadAccessRow);
			SetClassAccess(ClassRow, EVerseAccessLevel::Public, EVerseAccessLevel::Public);
			const TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> EnclosingAccess =
				GetVersePathAccess(*Storage, NoReadAccessRow, EVersePathAccessSetting::Read);
			TestTrue(TEXT("The enclosing row has no access level."),
				EnclosingAccess.HasError() && EnclosingAccess.GetError() == VersePathRegistry::NoAccessLevel);

			ExpectReadNoVisibleType(TEXT("An enclosing row without read access hides its class from outside its parent module"),
				ModuleBRow, ClassRow, EExpectedAccess::NotAllowed);
			ExpectReadNoVisibleType(TEXT("An enclosing row without read access allows its parent module"),
				ModuleARow, ClassRow, EExpectedAccess::Allowed);
			ExpectConstructNoVisibleType(TEXT("An enclosing row without read access allows construction from its parent module"),
				ModuleARow, ClassRow, EExpectedAccess::Allowed);

			// DomainRow is a top-level stub too, and like a VersePath-implied module it must not hide anything
			const RowHandle TopLevelClassRow = AddPathRow(EVersePathKind::Class, MakeSyntheticPath(TEXT("module_b/TopLevelClass")), ModuleBRow);
			SetClassAccess(TopLevelClassRow, EVerseAccessLevel::Public, EVerseAccessLevel::Public);
			ExpectReadNoVisibleType(TEXT("A top-level stub without read access is public"), ModuleARow, TopLevelClassRow, EExpectedAccess::Allowed);
		});

		It("HidesPublicFieldWhenDeclaringClassIsUnreadable", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const RowHandle HiddenModuleRow = AddModuleRow(MakeSyntheticPath(TEXT("module_b/hidden")), ModuleBRow);
			SetPathReadAccess(HiddenModuleRow, EVerseAccessLevel::Internal);
			ReparentPathRow(Unrelated.VerseRow, HiddenModuleRow);

			const RowHandle FieldRow = AddRegisteredDeclarationField(Unrelated, ValueType, EVerseAccessLevel::Public, FName("HiddenOwnerField"));
			if (!TestTrue(TEXT("Declared field row is valid."), FieldRow != InvalidRowHandle))
			{
				return;
			}

			ExpectRead(TEXT("Public field is hidden behind a declaring class in a hidden module"), ModuleARow, FieldRow, EExpectedAccess::NotAllowed);
			ExpectRead(TEXT("Public field is visible where its declaring class is readable"), ModuleBRow, FieldRow, EExpectedAccess::Allowed);
		});

		It("CapsTypeConstructionByReadAccessAndAbstractness", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			SetClassAccess(ValueType.VerseRow, EVerseAccessLevel::Internal, EVerseAccessLevel::Public);
			ExpectConstruct(TEXT("Public constructor on an internal type allows the declaring module"), ModuleARow, ValueType.TypeRow, EExpectedAccess::Allowed);
			TestFalse(TEXT("Public constructor on an internal type does not grant construction outside the module"),
				IsAllowed(Provider->CanConstruct(*Storage, ModuleBRow, ValueType.TypeRow)));

			SetClassAccess(ValueType.VerseRow, EVerseAccessLevel::Public, EVerseAccessLevel::Public);
			SetVersePathFlagForTesting(*Storage, ValueType.VerseRow, EVersePathFlag::Abstract, /*bSet=*/ true);
			TestTrue(TEXT("Constructing an abstract type through its TypeInfo row is an Abstract denial"),
				IsDenied(Provider->CanConstruct(*Storage, ModuleARow, ValueType.TypeRow), EVerseAccessDenial::Abstract));
			SetVersePathFlagForTesting(*Storage, ValueType.VerseRow, EVersePathFlag::Abstract, /*bSet=*/ false);
		});

		It("AccessFunctionsRefuseRowsWithoutThatSetting", [this]()
		{
			// A row with no access level, and Construct on a member, are each refused with their own error.
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const RowHandle StubRow = AddPathRow(EVersePathKind::Domain, MakeSyntheticPath(TEXT("module_a/no_access")), ModuleARow);
			const TValueOrError<void, UE::UnifiedError::FError> StubResult =
				SetVersePathAccess(*Storage, StubRow, EVersePathAccessSetting::Read, EVerseAccessLevel::Public);
			TestTrue(TEXT("Expected a placeholder row to be refused with NoAccessLevel."),
				StubResult.HasError() && StubResult.GetError() == VersePathRegistry::NoAccessLevel);

			const RowHandle MemberRow = AddPathRow(EVersePathKind::Field, ValueType.Path + TEXT("/RefusedMember"), ValueType.VerseRow);
			SetPathReadAccess(MemberRow, EVerseAccessLevel::Internal);
			const TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> MemberConstruct =
				GetVersePathAccess(*Storage, MemberRow, EVersePathAccessSetting::Construct);
			TestTrue(TEXT("Expected Construct on a member to be refused with NotConstructible."),
				MemberConstruct.HasError() && MemberConstruct.GetError() == VersePathRegistry::NotConstructible);
			TestEqual(TEXT("Expected the member's Read access to still be readable."),
				GetVersePathAccess(*Storage, MemberRow, EVersePathAccessSetting::Read).GetValueOr(EVerseAccessLevel::Public),
				EVerseAccessLevel::Internal);
		});

		It("ReplaceGrantAddsAndRemoves", [this]()
		{
			// Add, replace, then remove a single grant.
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			SetClassAccess(ValueType.VerseRow, EVerseAccessLevel::Scoped, EVerseAccessLevel::Public);
			TestTrue(TEXT("Expected no grantees before any grant is added."),
				GetVersePathAccessGranteeRows(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read).GetValueOr(TArray<RowHandle>()).IsEmpty());

			TestFalse(TEXT("Expected adding a grant to succeed."),
				ReplaceVersePathAccessGrant(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read, InvalidRowHandle, ModuleBRow).HasError());
			TArray<RowHandle> Grantees =
				GetVersePathAccessGranteeRows(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read).GetValueOr(TArray<RowHandle>());
			TestEqual(TEXT("Expected one grantee after adding."), Grantees.Num(), 1);
			TestTrue(TEXT("Expected the added grantee to be ModuleBRow."), Grantees.Contains(ModuleBRow));

			TestFalse(TEXT("Expected replacing a grant to succeed."),
				ReplaceVersePathAccessGrant(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read, ModuleBRow, ModuleARow).HasError());
			Grantees = GetVersePathAccessGranteeRows(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read).GetValueOr(TArray<RowHandle>());
			TestEqual(TEXT("Expected one grantee after replacing."), Grantees.Num(), 1);
			TestTrue(TEXT("Expected the replaced grantee to be ModuleARow."), Grantees.Contains(ModuleARow));

			TestFalse(TEXT("Expected removing a grant to succeed."),
				ReplaceVersePathAccessGrant(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read, ModuleARow, InvalidRowHandle).HasError());
			TestTrue(TEXT("Expected no grantees after removing."),
				GetVersePathAccessGranteeRows(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read).GetValueOr(TArray<RowHandle>()).IsEmpty());
		});

		It("WritesMarkTheRowAuthored", [this]()
		{
			// Setting an access level marks the row authored; adding a grantee that is already granted doesn't.
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			TestFalse(TEXT("Expected staging a grant to succeed."),
				ReplaceVersePathAccessGrant(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read, InvalidRowHandle, ModuleARow)
					.HasError());
			SetVersePathAccessAuthoredForTesting(*Storage, ValueType.VerseRow, /*bAuthored=*/ false);
			TestFalse(TEXT("Expected re-adding an existing grantee to succeed."),
				ReplaceVersePathAccessGrant(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read, InvalidRowHandle, ModuleARow)
					.HasError());
			TestFalse(TEXT("Expected re-adding an existing grantee to leave the row unauthored."),
				IsVersePathAccessAuthored(*Storage, ValueType.VerseRow).GetValueOr(true));
			TestTrue(TEXT("Expected ModuleARow to still be the only grantee."),
				GetVersePathAccessGranteeRows(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read).GetValueOr(TArray<RowHandle>())
					== TArray<RowHandle>{ModuleARow});

			TestFalse(TEXT("Expected setting Read access to succeed."),
				SetVersePathAccess(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read, EVerseAccessLevel::Internal).HasError());
			TestTrue(TEXT("Expected the row to be authored after setting."),
				IsVersePathAccessAuthored(*Storage, ValueType.VerseRow).GetValueOr(false));
		});

		It("PrefabUndoRestoresClassAccess", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const TSharedPtr<ITransactionObjectAnnotation> Annotation = ValueType.Prefab->FindOrCreateTransactionAnnotation();
			if (!TestTrue(TEXT("Expected the prefab to make an access annotation."), Annotation.IsValid()))
			{
				return;
			}

			TestFalse(TEXT("Expected setting Read access to succeed."),
				SetVersePathAccess(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read, EVerseAccessLevel::Scoped).HasError());
			TestFalse(TEXT("Expected adding a grant to succeed."),
				ReplaceVersePathAccessGrant(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read, InvalidRowHandle, ModuleARow)
					.HasError());

			ValueType.Prefab->PostEditUndo(Annotation);

			const TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> Read =
				GetVersePathAccess(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read);
			TestTrue(TEXT("Expected undo to put Read access back to Public."), Read.HasValue() && Read.GetValue() == EVerseAccessLevel::Public);
			TestTrue(TEXT("Expected undo to remove the added grant."),
				GetVersePathAccessGranteeRows(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read).GetValueOr(TArray<RowHandle>())
					.IsEmpty());
			TestFalse(TEXT("Expected undo to leave the row unauthored."), IsVersePathAccessAuthored(*Storage, ValueType.VerseRow).GetValueOr(true));
		});

		It("PrefabUndoRestoresAnEditAfterACompileAdoptsTheRow", [this]()
		{
			// A compile keeps authored access when it adopts a row, so the edit is still there to undo.
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const TSharedPtr<ITransactionObjectAnnotation> Annotation = ValueType.Prefab->FindOrCreateTransactionAnnotation();
			if (!TestTrue(TEXT("Expected the prefab to make an access annotation."), Annotation.IsValid()))
			{
				return;
			}

			TestFalse(TEXT("Expected setting Read access to succeed."),
				SetVersePathAccess(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read, EVerseAccessLevel::Internal).HasError());
			SetVersePathRegistryHandleForTesting(*Storage, ValueType.VerseRow, /*bHasRegistryHandle=*/ true);

			ValueType.Prefab->PostEditUndo(Annotation);
			SetVersePathRegistryHandleForTesting(*Storage, ValueType.VerseRow, /*bHasRegistryHandle=*/ false);

			const TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> Read =
				GetVersePathAccess(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read);
			TestTrue(TEXT("Expected undo to put Read access back to Public."), Read.HasValue() && Read.GetValue() == EVerseAccessLevel::Public);
			TestFalse(TEXT("Expected undo to leave the row unauthored."), IsVersePathAccessAuthored(*Storage, ValueType.VerseRow).GetValueOr(true));
		});

		It("EpicInternalRefusedOutsideModule", [this]()
		{
			// EpicInternal is refused off an Epic-internal module, and allowed under one.
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const EVerseAccessLevel BeforeAccess = GetVersePathAccess(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read)
				.GetValueOr(EVerseAccessLevel::Public);
			const TValueOrError<void, UE::UnifiedError::FError> RefusedResult =
				SetVersePathAccess(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read, EVerseAccessLevel::EpicInternal);
			TestTrue(TEXT("Expected EpicInternal to be refused with EpicInternalNotAllowed on a class outside an Epic-internal module."),
				RefusedResult.HasError() && RefusedResult.GetError() == VersePathRegistry::EpicInternalNotAllowed);
			TestEqual(TEXT("Expected the access value to be unchanged after the refusal."),
				GetVersePathAccess(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read).GetValueOr(EVerseAccessLevel::Public), BeforeAccess);

			UObject* BaseCDO = GetClassDefaultObject(Base);
			const RowHandle FieldRow = AddFieldWithValue(AddCdoObjectRow(Base), *BaseCDO, ValueType, FName("EpicInternalField"));
			const TValueOrError<void, UE::UnifiedError::FError> FieldResult =
				UE::Editor::DataStorage::SetFieldAccess(*Storage, FieldRow, EVerseAccessVerb::Read, EVerseAccessLevel::EpicInternal);
			TestTrue(TEXT("Expected EpicInternal on a field to be refused with EpicInternalNotAllowed outside an Epic-internal module."),
				FieldResult.HasError() && FieldResult.GetError() == VersePathRegistry::EpicInternalNotAllowed);
			TestFalse(TEXT("Expected the refused field to have no authored access."), HasAuthoredFieldReadAccess(FieldRow));

			UEntityPrefab* EpicPrefab = CreateTestPrefab(TEXT("EpicInternalAllowed"));
			if (!TestNotNull(TEXT("Expected the epic-internal test prefab to be valid."), EpicPrefab))
			{
				return;
			}
			const FRegisteredClass EpicClass = RegisterClassInModule(*EpicPrefab, EpicModuleRow);
			TestFalse(TEXT("Expected EpicInternal to succeed under an Epic-internal module."),
				SetVersePathAccess(*Storage, EpicClass.VerseRow, EVersePathAccessSetting::Read, EVerseAccessLevel::EpicInternal).HasError());
			TestEqual(TEXT("Expected the row to report EpicInternal after the write."),
				GetVersePathAccess(*Storage, EpicClass.VerseRow, EVersePathAccessSetting::Read).GetValueOr(EVerseAccessLevel::Public),
				EVerseAccessLevel::EpicInternal);
		});

		It("GrantsMintStubsForUnknownPaths", [this]()
		{
			// An unresolved grant path gets a stub row rather than being dropped, so a grant can name a module that isn't registered yet.
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			SetClassAccess(ValueType.VerseRow, EVerseAccessLevel::Scoped, EVerseAccessLevel::Public);

			const FString UnknownPath = MakeSyntheticPath(TEXT("module_not_registered_yet"));
			const FPathRowSnapshot BeforeSnapshot = SnapshotPathRows(TArray<FString>{ UnknownPath });

			TArray<FString> RequestedPaths;
			RequestedPaths.Add(ModuleBPath);
			RequestedPaths.Add(UnknownPath);

			const TValueOrError<TArray<FString>, UE::UnifiedError::FError> GrantResult =
				SetVersePathAccessGrants(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read, RequestedPaths);
			TestTrue(TEXT("Expected minting a stub for an unknown path to succeed with nothing dropped."),
				GrantResult.HasValue() && GrantResult.GetValue().IsEmpty());
			TrackPathRowCreatedSinceSnapshot(UnknownPath, BeforeSnapshot);

			const TArray<FString> AppliedPaths =
				GetVersePathAccessGrants(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read).GetValueOr(TArray<FString>());
			TestEqual(TEXT("Expected both paths to be granted."), AppliedPaths.Num(), 2);
			TestTrue(TEXT("Expected ModuleBPath to be granted."),
				AppliedPaths.Contains(NormalizeVersePathForLookup(ModuleBPath)));
			TestTrue(TEXT("Expected the new stub to be granted."),
				AppliedPaths.Contains(NormalizeVersePathForLookup(UnknownPath)));
		});

		It("GrantsDropPathsTheRowCannotGrant", [this]()
		{
			// Only an Epic-internal row can grant an epic_internal scope; malformed paths and non-Verse grantees are refused.
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			SetClassAccess(ValueType.VerseRow, EVerseAccessLevel::Scoped, EVerseAccessLevel::Public);

			TArray<FString> RequestedPaths;
			RequestedPaths.Add(ModuleBPath);
			RequestedPaths.Add(EpicModulePath);
			RequestedPaths.Add(TEXT("no_leading_slash"));
			RequestedPaths.Add(FString());
			const TValueOrError<TArray<FString>, UE::UnifiedError::FError> GrantResult =
				SetVersePathAccessGrants(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read, RequestedPaths);
			if (!TestTrue(TEXT("Expected the grant write to succeed."), GrantResult.HasValue()))
			{
				return;
			}
			TestEqual(TEXT("Expected the epic_internal scope and both malformed paths to be dropped."), GrantResult.GetValue().Num(), 3);
			TestTrue(TEXT("Expected the epic_internal scope to be dropped."), GrantResult.GetValue().Contains(EpicModulePath));
			TestTrue(TEXT("Expected a path without a leading '/' to be dropped."), GrantResult.GetValue().Contains(TEXT("no_leading_slash")));
			const TArray<RowHandle> Grantees =
				GetVersePathAccessGranteeRows(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read).GetValueOr(TArray<RowHandle>());
			TestEqual(TEXT("Expected only the ordinary module to be granted."), Grantees.Num(), 1);
			TestTrue(TEXT("Expected ModuleBRow to be granted."), Grantees.Contains(ModuleBRow));

			const TValueOrError<void, UE::UnifiedError::FError> EpicScopeResult =
				ReplaceVersePathAccessGrant(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read, InvalidRowHandle, EpicModuleRow);
			TestTrue(TEXT("Expected granting an epic_internal scope to be refused with EpicInternalScopeGrantNotAllowed."),
				EpicScopeResult.HasError() && EpicScopeResult.GetError() == VersePathRegistry::EpicInternalScopeGrantNotAllowed);

			const TValueOrError<void, UE::UnifiedError::FError> TypeRowResult =
				ReplaceVersePathAccessGrant(*Storage, ValueType.VerseRow, EVersePathAccessSetting::Read, InvalidRowHandle, ValueType.TypeRow);
			TestTrue(TEXT("Expected a grantee that isn't a Verse path row to be refused with NotAVersePathRow."),
				TypeRowResult.HasError() && TypeRowResult.GetError() == VersePathRegistry::NotAVersePathRow);

			UEntityPrefab* EpicPrefab = CreateTestPrefab(TEXT("EpicInternalGrantor"));
			if (!TestNotNull(TEXT("Expected the epic-internal test prefab to be valid."), EpicPrefab))
			{
				return;
			}
			const FRegisteredClass EpicClass = RegisterClassInModule(*EpicPrefab, EpicModuleRow);
			SetClassAccess(EpicClass.VerseRow, EVerseAccessLevel::Scoped, EVerseAccessLevel::Public);
			TestFalse(TEXT("Expected an Epic-internal row to grant an epic_internal scope."),
				ReplaceVersePathAccessGrant(*Storage, EpicClass.VerseRow, EVersePathAccessSetting::Read, InvalidRowHandle, EpicModuleRow).HasError());
			TestTrue(TEXT("Expected EpicModuleRow to be granted."),
				GetVersePathAccessGranteeRows(*Storage, EpicClass.VerseRow, EVersePathAccessSetting::Read).GetValueOr(TArray<RowHandle>())
					.Contains(EpicModuleRow));
		});

		It("RowFunctionsRefuseNonVersePathRows", [this]()
		{
			// A live row that isn't a Verse path row, and a removed one, are refused with NotAVersePathRow.
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> ParentResult = GetVersePathParentRow(*Storage, ValueType.TypeRow);
			TestTrue(TEXT("Expected the parent of a type row to be refused."),
				ParentResult.HasError() && ParentResult.GetError() == VersePathRegistry::NotAVersePathRow);
			const TValueOrError<TArray<RowHandle>, UE::UnifiedError::FError> ChildrenResult = GetVersePathChildRows(*Storage, ValueType.TypeRow);
			TestTrue(TEXT("Expected the children of a type row to be refused."),
				ChildrenResult.HasError() && ChildrenResult.GetError() == VersePathRegistry::NotAVersePathRow);
			const TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> AccessResult =
				GetVersePathAccess(*Storage, ValueType.TypeRow, EVersePathAccessSetting::Read);
			TestTrue(TEXT("Expected the access level of a type row to be refused."),
				AccessResult.HasError() && AccessResult.GetError() == VersePathRegistry::NotAVersePathRow);

			const RowHandle RemovedRow = AddPathRow(EVersePathKind::Class, MakeSyntheticPath(TEXT("module_a/RemovedClass")), ModuleARow);
			Storage->RemoveRow(RemovedRow);
			const TValueOrError<EVersePathKind, UE::UnifiedError::FError> RemovedKind = GetVersePathKind(*Storage, RemovedRow);
			TestTrue(TEXT("Expected a removed row to be refused."),
				RemovedKind.HasError() && RemovedKind.GetError() == VersePathRegistry::NotAVersePathRow);
		});

		It("ResolvesAndReadsStagedRows", [this]()
		{
			// Lookups normalize their input, and the readers report what the staged rows hold.
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> EmptyPath = ResolveVersePathRow(*Storage, FString());
			TestTrue(TEXT("Expected an empty path to be refused with InvalidVersePath."),
				EmptyPath.HasError() && EmptyPath.GetError() == VersePathRegistry::InvalidVersePath);
			const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> RelativePath = ResolveVersePathRow(*Storage, TEXT("no_leading_slash"));
			TestTrue(TEXT("Expected a path without a leading '/' to be refused with InvalidVersePath."),
				RelativePath.HasError() && RelativePath.GetError() == VersePathRegistry::InvalidVersePath);

			const int32 DomainEnd = ModuleAPath.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, 1);
			const FString UpperDomainPath = ModuleAPath.Left(DomainEnd).ToUpper() + ModuleAPath.RightChop(DomainEnd);
			TestEqual(TEXT("Expected an upper-case domain to resolve the same row."),
				ResolveVersePathRow(*Storage, UpperDomainPath).GetValueOr(FTedsRowHandle{}), ModuleARow);
			TestEqual(TEXT("Expected a class to resolve its own Verse path row."),
				ResolveClassVersePathRow(*Storage, *ValueType.Class).GetValueOr(FTedsRowHandle{}), ValueType.VerseRow);

			TestTrue(TEXT("Expected ModuleA to list its child module."),
				GetVersePathChildRows(*Storage, ModuleARow).GetValueOr(TArray<RowHandle>()).Contains(ModuleAChildRow));
			TestTrue(TEXT("Expected the Epic domain to be an epic_internal scope."),
				HasVersePathFlag(*Storage, EpicDomainRow, EVersePathFlag::EpicInternalScope).GetValueOr(false));
			TestFalse(TEXT("Expected the ordinary domain not to be an epic_internal scope."),
				HasVersePathFlag(*Storage, DomainRow, EVersePathFlag::EpicInternalScope).GetValueOr(true));
			TestTrue(TEXT("Expected EpicInternal to be legal under the Epic module."),
				IsEpicInternalAccessAllowed(*Storage, EpicModuleRow).GetValueOr(false));
			TestFalse(TEXT("Expected EpicInternal not to be legal under ModuleA."),
				IsEpicInternalAccessAllowed(*Storage, ModuleARow).GetValueOr(true));

			const RowHandle ClassRow = AddPathRow(EVersePathKind::Class, MakeSyntheticPath(TEXT("module_a/FindClass")), ModuleARow);
			SetClassAccess(ClassRow, EVerseAccessLevel::Public, EVerseAccessLevel::Public);
			SetCompiledVersePathAccessForTesting(*Storage, ClassRow, EVersePathAccessSetting::Read, FVerseAccessSpecifier());
			const TValueOrError<TOptional<EVerseAccessLevel>, UE::UnifiedError::FError> FoundRead =
				FindVersePathAccess(*Storage, ClassRow, EVersePathAccessSetting::Read);
			TestTrue(TEXT("Expected Find to report no Read level of the row's own."), FoundRead.HasValue() && !FoundRead.GetValue().IsSet());
			TestEqual(TEXT("Expected Get to fall back to Internal for a nested row."),
				GetVersePathAccess(*Storage, ClassRow, EVersePathAccessSetting::Read).GetValueOr(EVerseAccessLevel::Public),
				EVerseAccessLevel::Internal);
			const TOptional<EVerseAccessLevel> FoundConstruct =
				FindVersePathAccess(*Storage, ClassRow, EVersePathAccessSetting::Construct).GetValueOr(TOptional<EVerseAccessLevel>());
			TestTrue(TEXT("Expected Find to report the Construct level that was set."),
				FoundConstruct.IsSet() && FoundConstruct.GetValue() == EVerseAccessLevel::Public);
		});

		It("InheritsByReadAccessConstructorAccessAndFinality", [this]()
		{
			if (!RequireReady())
			{
				return;
			}

			const RowHandle ClassRow = AddPathRow(EVersePathKind::Class, MakeSyntheticPath(TEXT("module_a/InheritedClass")), ModuleARow);
			SetClassAccess(ClassRow, EVerseAccessLevel::Public, EVerseAccessLevel::Internal);
			ExpectInherit(TEXT("An internal constructor allows inheriting from the declaring module"), ModuleARow, ClassRow, EExpectedAccess::Allowed);
			ExpectInherit(TEXT("An internal constructor refuses inheriting from another module"), ModuleBRow, ClassRow, EExpectedAccess::NotAllowed);

			SetClassAccess(ClassRow, EVerseAccessLevel::Public, EVerseAccessLevel::Public);
			SetVersePathFlagForTesting(*Storage, ClassRow, EVersePathFlag::Abstract, /*bSet=*/ true);
			ExpectInherit(TEXT("An abstract class can be inherited from"), ModuleBRow, ClassRow, EExpectedAccess::Allowed);
			ExpectConstructNoVisibleType(TEXT("An abstract class still cannot be constructed"), ModuleBRow, ClassRow, EExpectedAccess::NotAllowed);
			SetVersePathFlagForTesting(*Storage, ClassRow, EVersePathFlag::Abstract, /*bSet=*/ false);

			SetVersePathFlagForTesting(*Storage, ClassRow, EVersePathFlag::Final, /*bSet=*/ true);
			ExpectInherit(TEXT("A final class cannot be inherited from"), ModuleARow, ClassRow, EExpectedAccess::NotAllowed);
			TestTrue(TEXT("Inheriting from a final class is a Final denial."), IsDenied(Provider->CanInherit(*Storage, ModuleARow, ClassRow), EVerseAccessDenial::Final));
			TestTrue(TEXT("Inheriting with no scope is a ScopeUnresolved error."),
				IsError(Provider->CanInherit(*Storage, InvalidRowHandle, ClassRow), EVerseAccessError::ScopeUnresolved));
			SetVersePathFlagForTesting(*Storage, ClassRow, EVersePathFlag::Final, /*bSet=*/ false);

			TestTrue(TEXT("Inheriting a non-final class with no scope is a ScopeUnresolved error."),
				IsError(Provider->CanInherit(*Storage, InvalidRowHandle, ClassRow), EVerseAccessError::ScopeUnresolved));

			SetClassAccess(ClassRow, EVerseAccessLevel::Internal, EVerseAccessLevel::Public);
			ExpectInherit(TEXT("An unreadable class cannot be inherited from"), ModuleBRow, ClassRow, EExpectedAccess::NotAllowed);
		});

		It("ReportsWhyAccessIsRefused", [this]()
		{
			if (!RequireReady())
			{
				return;
			}

			const RowHandle ClassRow = AddPathRow(EVersePathKind::Class, MakeSyntheticPath(TEXT("module_a/ReasonClass")), ModuleARow);
			SetClassAccess(ClassRow, EVerseAccessLevel::Internal, EVerseAccessLevel::Public);

			TestTrue(TEXT("An allowed read is allowed."), IsAllowed(Provider->CanRead(*Storage, ModuleARow, ClassRow)));

			const FVerseAccessResult Denied = Provider->CanRead(*Storage, ModuleBRow, ClassRow);
			TestTrue(TEXT("A denied internal read is an access level denial."), IsDenied(Denied, EVerseAccessDenial::AccessLevel));
			if (Denied.HasValue())
			{
				TestEqual(TEXT("A denied internal read is about the class."), Denied.GetValue().Denial.SubjectRow, ClassRow);
				const FString DeniedText = Provider->DescribeDenial(*Storage, Denied.GetValue().Denial).ToString();
				TestTrue(TEXT("A denied internal read names who may read it."), DeniedText.Contains(TEXT("from subpaths of")));
				TestTrue(TEXT("A denied internal read names the declaring module."), DeniedText.Contains(TEXT("module_a")));
			}

			SetClassAccess(ClassRow, EVerseAccessLevel::Public, EVerseAccessLevel::Public);
			SetVersePathFlagForTesting(*Storage, ClassRow, EVersePathFlag::Abstract, /*bSet=*/ true);
			const FVerseAccessResult Abstract = Provider->CanConstruct(*Storage, ModuleARow, ClassRow);
			TestTrue(TEXT("Constructing an abstract class is an Abstract denial."), IsDenied(Abstract, EVerseAccessDenial::Abstract));
			if (Abstract.HasValue())
			{
				TestTrue(TEXT("Constructing an abstract class says it is abstract."),
					Provider->DescribeDenial(*Storage, Abstract.GetValue().Denial).ToString().Contains(TEXT("abstract")));
			}
			TestTrue(TEXT("Constructing with no scope is a ScopeUnresolved error."),
				IsError(Provider->CanConstruct(*Storage, InvalidRowHandle, ClassRow), EVerseAccessError::ScopeUnresolved));
			SetVersePathFlagForTesting(*Storage, ClassRow, EVersePathFlag::Abstract, /*bSet=*/ false);
			TestTrue(TEXT("Reading with no scope is a ScopeUnresolved error."),
				IsError(Provider->CanRead(*Storage, InvalidRowHandle, ClassRow), EVerseAccessError::ScopeUnresolved));

			SetClassAccess(ClassRow, EVerseAccessLevel::Internal, EVerseAccessLevel::Public);
			const FVerseAccessResult NoScope = Provider->CanRead(*Storage, InvalidRowHandle, ClassRow);
			TestTrue(TEXT("A read denied only for want of a scope is a ScopeUnresolved error."), IsError(NoScope, EVerseAccessError::ScopeUnresolved));
			if (NoScope.HasError())
			{
				TestTrue(TEXT("A ScopeUnresolved error says there is no scope."),
					Provider->DescribeError(*Storage, NoScope.GetError()).ToString().Contains(TEXT("no editing scope")));
			}

			const FVerseAccessResult NoTarget = Provider->CanRead(*Storage, ModuleARow, InvalidRowHandle);
			TestTrue(TEXT("A read of no target is a TargetUnresolved error."), IsError(NoTarget, EVerseAccessError::TargetUnresolved));
			if (NoTarget.HasError())
			{
				TestFalse(TEXT("A TargetUnresolved error describes itself."), Provider->DescribeError(*Storage, NoTarget.GetError()).IsEmpty());
			}
		});

		It("ExplainsRefusalByEnclosingModule", [this]()
		{
			if (!RequireReady())
			{
				return;
			}

			const RowHandle ReasonsRow = AddModuleRow(MakeSyntheticPath(TEXT("module_a/reasons")), ModuleARow);
			const RowHandle HiddenModuleRow = AddModuleRow(MakeSyntheticPath(TEXT("module_a/reasons/hidden")), ReasonsRow);
			const RowHandle ClassRow =
				AddPathRow(EVersePathKind::Class, MakeSyntheticPath(TEXT("module_a/reasons/hidden/PublicClass")), HiddenModuleRow);
			SetClassAccess(ClassRow, EVerseAccessLevel::Public, EVerseAccessLevel::Public);
			SetPathReadAccess(HiddenModuleRow, EVerseAccessLevel::Internal);

			const FVerseAccessResult Result = Provider->CanRead(*Storage, ModuleBRow, ClassRow);
			TestTrue(TEXT("A public class in an internal module is hidden from outside it by an access level denial."),
				IsDenied(Result, EVerseAccessDenial::AccessLevel));
			if (!Result.HasValue())
			{
				return;
			}
			TestEqual(TEXT("The denial is about the enclosing module, not the class."), Result.GetValue().Denial.SubjectRow, HiddenModuleRow);

			const FString Reason = Provider->DescribeDenial(*Storage, Result.GetValue().Denial).ToString();
			const FString HiddenModulePath = GetVersePathStringForRow(*Storage, HiddenModuleRow).GetValueOr(FString());
			TestTrue(TEXT("The reason names the enclosing module that hides the class."), Reason.Contains(FString::Printf(TEXT("'%s'"), *HiddenModulePath)));
			TestFalse(TEXT("The reason does not blame the public class itself."), Reason.Contains(TEXT("PublicClass")));
		});

		It("NamesFieldInFieldRefusal", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}

			const RowHandle FieldRow = AddFieldWithValue(AddCdoObjectRow(Base), *GetClassDefaultObject(Base), ValueType, FName("ReasonPrivateField"));
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Private);

			const FVerseAccessResult Result = Provider->CanRead(*Storage, Derived.VerseRow, FieldRow);
			TestTrue(TEXT("A private field is hidden from a subclass by an access level denial."), IsDenied(Result, EVerseAccessDenial::AccessLevel));
			if (!Result.HasValue())
			{
				return;
			}
			TestEqual(TEXT("The denial is about the field."), Result.GetValue().Denial.SubjectRow, FieldRow);

			const FString Reason = Provider->DescribeDenial(*Storage, Result.GetValue().Denial).ToString();
			TestTrue(TEXT("The reason names the field."), Reason.Contains(TEXT("'ReasonPrivateField'")));
			TestTrue(TEXT("The reason names the declaring class as the only place it is accessible from."),
				Reason.Contains(
					FString::Printf(TEXT("from subpaths of %s"), *GetVersePathStringForRow(*Storage, Base.VerseRow).GetValueOr(FString()))));

			TestTrue(TEXT("A private field read with no scope is a ScopeUnresolved error."),
				IsError(Provider->CanRead(*Storage, InvalidRowHandle, FieldRow), EVerseAccessError::ScopeUnresolved));

			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Protected);
			const FVerseAccessResult ProtectedResult = Provider->CanRead(*Storage, Unrelated.VerseRow, FieldRow);
			TestTrue(TEXT("A protected field is hidden from an unrelated class by an access level denial."),
				IsDenied(ProtectedResult, EVerseAccessDenial::AccessLevel));
			if (!ProtectedResult.HasValue())
			{
				return;
			}
			const FString ProtectedReason = Provider->DescribeDenial(*Storage, ProtectedResult.GetValue().Denial).ToString();
			TestTrue(TEXT("The protected reason names the declaring class's subtypes as the only place it is accessible from."),
				ProtectedReason.Contains(
					FString::Printf(TEXT("from subtypes of %s"), *GetVersePathStringForRow(*Storage, Base.VerseRow).GetValueOr(FString()))));
		});

		It("ExplainsFieldRefusalByValueType", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FRegisteredClass Base;
			FRegisteredClass Derived;
			FRegisteredClass Unrelated;
			FRegisteredClass ValueType;
			if (!RegisterCoreClasses(Base, Derived, Unrelated, ValueType))
			{
				return;
			}
			SetSuperClassRow(ValueType.TypeRow, InvalidRowHandle);

			const RowHandle FieldRow = AddFieldWithValue(AddCdoObjectRow(Base), *GetClassDefaultObject(Base), ValueType, FName("ReasonHiddenValueType"));
			SetFieldReadAccess(FieldRow, EVerseAccessLevel::Public);
			SetClassAccess(ValueType.VerseRow, EVerseAccessLevel::Private);

			const FVerseAccessResult Result = Provider->CanRead(*Storage, Derived.VerseRow, FieldRow);
			TestTrue(TEXT("A public field holding an unreadable type with no readable ancestor is hidden by an access level denial."),
				IsDenied(Result, EVerseAccessDenial::AccessLevel));
			if (!Result.HasValue())
			{
				return;
			}
			TestNotEqual(TEXT("The denial is about the value's type, not the field."), Result.GetValue().Denial.SubjectRow, FieldRow);

			const FString Reason = Provider->DescribeDenial(*Storage, Result.GetValue().Denial).ToString();
			TestFalse(TEXT("The reason does not blame the public field."), Reason.Contains(TEXT("SyntheticFieldValue")));
			TestTrue(TEXT("The reason says who may access the value's type."), Reason.Contains(TEXT("from subpaths of")));
		});

		It("ReportsConstructionAndInheritanceDenials", [this]()
		{
			if (!RequireReady())
			{
				return;
			}

			const RowHandle ModuleRow = AddModuleRow(MakeSyntheticPath(TEXT("module_a/errors")), ModuleARow);
			SetPathReadAccess(ModuleRow, EVerseAccessLevel::Public);
			const RowHandle InterfaceRow = AddPathRow(EVersePathKind::Interface, MakeSyntheticPath(TEXT("module_a/ErrorInterface")), ModuleARow);
			SetClassAccess(InterfaceRow, EVerseAccessLevel::Public, EVerseAccessLevel::Public);
			const RowHandle ClassRow = AddPathRow(EVersePathKind::Class, MakeSyntheticPath(TEXT("module_a/ErrorClass")), ModuleARow);
			SetClassAccess(ClassRow, EVerseAccessLevel::Public, EVerseAccessLevel::Internal);

			TestTrue(TEXT("Constructing an interface is an Interface denial."),
				IsDenied(Provider->CanConstruct(*Storage, ModuleARow, InterfaceRow), EVerseAccessDenial::Interface));
			TestTrue(TEXT("Inheriting from an interface is allowed."), IsAllowed(Provider->CanInherit(*Storage, ModuleARow, InterfaceRow)));
			TestTrue(TEXT("Constructing a module is a NotAClass denial."),
				IsDenied(Provider->CanConstruct(*Storage, ModuleARow, ModuleRow), EVerseAccessDenial::NotAClass));
			TestTrue(TEXT("Inheriting from a module is a NotAClassOrInterface denial."),
				IsDenied(Provider->CanInherit(*Storage, ModuleARow, ModuleRow), EVerseAccessDenial::NotAClassOrInterface));
			TestTrue(TEXT("Constructing a module with no scope is a ScopeUnresolved error."),
				IsError(Provider->CanConstruct(*Storage, InvalidRowHandle, ModuleRow), EVerseAccessError::ScopeUnresolved));
			TestTrue(TEXT("An internal constructor denies construction from another module as an AccessLevel denial."),
				IsDenied(Provider->CanConstruct(*Storage, ModuleBRow, ClassRow), EVerseAccessDenial::AccessLevel));
			TestTrue(TEXT("An internal constructor denies inheritance from another module as a SupertypeConstructorAccess denial."),
				IsDenied(Provider->CanInherit(*Storage, ModuleBRow, ClassRow), EVerseAccessDenial::SupertypeConstructorAccess));

			SetCompiledVersePathAccessForTesting(*Storage, ClassRow, EVersePathAccessSetting::Construct, FVerseAccessSpecifier());
			TestTrue(TEXT("A class with no constructor access to check is an Unspecified denial."),
				IsDenied(Provider->CanConstruct(*Storage, ModuleARow, ClassRow), EVerseAccessDenial::Unspecified));
			TestTrue(TEXT("A class with no constructor access to check cannot be inherited from either."),
				IsDenied(Provider->CanInherit(*Storage, ModuleARow, ClassRow), EVerseAccessDenial::SupertypeConstructorAccess));
		});

	}
}

#undef LOCTEXT_NAMESPACE
#endif // WITH_AUTOMATION_WORKER
