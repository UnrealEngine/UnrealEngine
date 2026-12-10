// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "Component.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "DataStorage/RowHandle.h"
#include "Editor.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "EntityTestUtils.h"
#include "Internationalization/Text.h"
#include "LevelEntity.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/TextBuffer.h"
#include "ObjectTools.h"
#include "SceneGraphUtil.h"
#include "ScopedTransaction.h"
#include "Templates/UniquePtr.h"
#include "TransformEntityComponent.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/OverridableManager.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/Package.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

#define LOCTEXT_NAMESPACE "VerseFieldAdoptionGateTests"

namespace UE::VerseFieldAdoptionGateTests
{
	using namespace UE::Editor::DataStorage;
	namespace VerseFields = UE::EntityEditor::VerseFields;

	BEGIN_DEFINE_SPEC(FVerseFieldAdoptionGateSpec, "SceneGraph.EditorWorkflows.VerseFieldAdoptionGate",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

		TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext;
		ICoreProvider* Storage = nullptr;
		ICompatibilityProvider* Compatibility = nullptr;
		TArray<FTedsRowHandle> RowsToRemove;
		TArray<const UObject*> MappedObjects;
		TArray<UObject*> RootedObjects;
		// FVerseFieldMayHaveOrphansTag lives in a private header, so it is looked up by reflection.
		const UScriptStruct* OrphansTagType = nullptr;
		bool bUsedTransactions = false;
		// Prefabs made by the inherited fixtures, force-deleted after each spec.
		TArray<UObject*> Assets;
		bool bRegisteredTestMountPoint = false;
		bool bReady = false;

		bool RequireReady()
		{
			if (!bReady)
			{
				AddError(TEXT("Verse field adoption gate fixture did not finish setup."));
			}
			return bReady;
		}

		UObject& NewValueObject()
		{
			UTextBuffer* Object = NewObject<UTextBuffer>(GetTransientPackage(), NAME_None, RF_Transient);
			Object->AddToRoot();
			RootedObjects.Add(Object);
			return *Object;
		}

		// A synthetic UObject row that the compatibility layer doesn't know about.
		FTedsRowHandle AddObjectRow(UObject& Object)
		{
			const TableHandle Table = Storage->FindTable(FName("Editor_StandardUObjectTable"));
			if (Table == InvalidTableHandle)
			{
				AddError(TEXT("Expected table 'Editor_StandardUObjectTable' to be registered."));
				return FTedsRowHandle{};
			}

			const FTedsRowHandle Row = Storage->AddRow(Table);
			RowsToRemove.Add(Row);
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
			return Row;
		}

		FTedsRowHandle AddObjectRow()
		{
			return AddObjectRow(NewValueObject());
		}

		// A synthetic row that FindRowWithCompatibleObject resolves for Object.
		FTedsRowHandle AddMappedObjectRow(UObject& Object)
		{
			if (Storage->IsRowAvailable(Storage->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(&Object))))
			{
				AddError(FString::Printf(TEXT("Object '%s' is already mapped to a live row."), *Object.GetName()));
				return FTedsRowHandle{};
			}

			const FTedsRowHandle Row = AddObjectRow(Object);
			if (Row == FTedsRowHandle{})
			{
				return FTedsRowHandle{};
			}
			Storage->MapRow(ICompatibilityProvider::ObjectMappingDomain, FMapKey(&Object), Row);
			MappedObjects.Add(&Object);
			return Row;
		}

		FTedsRowHandle ResolveField(FTedsRowHandle OwnerRow, FTedsRowHandle ValueRow, FName ValueName)
		{
			const FTedsRowHandle FieldRow = VerseFields::FindOrCreateEntityFieldRow(
				*Storage, OwnerRow, ValueRow, UTextBuffer::StaticClass(), ValueName);
			if (!Storage->IsRowAssigned(FieldRow))
			{
				AddError(FString::Printf(TEXT("Field resolution for '%s' did not return an assigned row."), *ValueName.ToString()));
				return FTedsRowHandle{};
			}
			RowsToRemove.AddUnique(FieldRow);
			return FieldRow;
		}

		// Resolves the way the component sync processor does, against the component's real compatibility row.
		FTedsRowHandle ResolveComponentField(FTedsRowHandle OwnerRow, FTedsRowHandle ComponentRow, const verse::component& Component)
		{
			const FTedsRowHandle FieldRow = VerseFields::FindOrCreateComponentFieldRow(
				*Storage, OwnerRow, ComponentRow, Component.GetClass(), Component.GetFName());
			if (!Storage->IsRowAssigned(FieldRow))
			{
				AddError(FString::Printf(TEXT("Field resolution for component '%s' did not return an assigned row."), *Component.GetName()));
				return FTedsRowHandle{};
			}
			RowsToRemove.AddUnique(FieldRow);
			return FieldRow;
		}

		// Creates the component inside an immediate scope, so its compatibility row is assigned now rather than on the next tick.
		verse::transform_component* CreateComponentWithRow(verse::entity& Owner)
		{
			FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
			return UE::SceneGraphAPI::CreateComponent<verse::transform_component>(&Owner);
		}

		// The compatibility row for a real scene graph object, registered now if the compatibility layer hasn't yet.
		FTedsRowHandle FindOrAddCompatibleRow(UObject& Object)
		{
			if (!Storage->IsRowAssigned(Compatibility->FindRowWithCompatibleObject(&Object)))
			{
				// Only helps an object nothing has queued yet; a queued registration stays unassigned until the next tick.
				FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
				Compatibility->AddCompatibleObject(&Object);
			}
			const FTedsRowHandle Row = Compatibility->FindRowWithCompatibleObject(&Object);
			TestTrue(FString::Printf(TEXT("'%s' has an assigned compatibility row."), *Object.GetName()), Storage->IsRowAssigned(Row));
			return Row;
		}

		// Proves OwnerRow keeps no field named ValueName: even a tagged owner then creates a new field instead of adopting one.
		void ExpectNoFieldNamed(const TCHAR* What, FTedsRowHandle OwnerRow, FName ValueName, FTedsRowHandle RemovedFieldRow)
		{
			VerseFields::MarkFieldOwnerMayHaveOrphans(*Storage, OwnerRow);
			const FTedsRowHandle ProbeValueRow = AddObjectRow();
			const FTedsRowHandle ProbeFieldRow = ResolveField(OwnerRow, ProbeValueRow, ValueName);
			ExpectNewRow(What, ProbeFieldRow, RemovedFieldRow);
			ExpectLinked(What, ProbeFieldRow, OwnerRow, ProbeValueRow);
		}

		FTedsRowHandle GetValueRow(FTedsRowHandle FieldRow)
		{
			const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> Result = VerseFields::GetFieldValueRow(*Storage, FieldRow);
			if (Result.HasError())
			{
				AddError(FString::Printf(TEXT("Row %llu is not a Field row."), FieldRow.AsNumber()));
				return FTedsRowHandle{};
			}
			return Result.GetValue();
		}

		FTedsRowHandle GetOwnerRow(FTedsRowHandle FieldRow)
		{
			const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> Result = VerseFields::GetFieldOwnerRow(*Storage, FieldRow);
			if (Result.HasError())
			{
				AddError(FString::Printf(TEXT("Row %llu is not a Field row."), FieldRow.AsNumber()));
				return FTedsRowHandle{};
			}
			return Result.GetValue();
		}

		void ExpectSameRow(const TCHAR* What, FTedsRowHandle Actual, FTedsRowHandle Expected)
		{
			if (Actual != Expected)
			{
				AddError(FString::Printf(TEXT("%s: expected row %llu, got %llu."), What, Expected.AsNumber(), Actual.AsNumber()));
			}
		}

		void ExpectNewRow(const TCHAR* What, FTedsRowHandle Actual, FTedsRowHandle Unexpected)
		{
			if (Actual == FTedsRowHandle{} || Actual == Unexpected)
			{
				AddError(FString::Printf(TEXT("%s: expected a new row other than %llu, got %llu."), What, Unexpected.AsNumber(), Actual.AsNumber()));
			}
		}

		void ExpectLinked(const TCHAR* What, FTedsRowHandle FieldRow, FTedsRowHandle OwnerRow, FTedsRowHandle ValueRow)
		{
			ExpectSameRow(*FString::Printf(TEXT("%s (owner)"), What), GetOwnerRow(FieldRow), OwnerRow);
			ExpectSameRow(*FString::Printf(TEXT("%s (value)"), What), GetValueRow(FieldRow), ValueRow);
			ExpectSameRow(*FString::Printf(TEXT("%s (value lookup)"), What), VerseFields::FindFieldRowForValue(*Storage, ValueRow), FieldRow);
		}

		// Deletes a value without telling the fields: CleanUp drops the value link and its owner gets no tag.
		void RemoveValueRow(FTedsRowHandle FieldRow, FTedsRowHandle ValueRow)
		{
			Storage->RemoveRow(ValueRow);
			TestFalse(TEXT("The removed value row is gone."), Storage->IsRowAvailable(ValueRow));
			ExpectSameRow(TEXT("Removing the value drops the field's value link"), GetValueRow(FieldRow), FTedsRowHandle{});
		}

		// Every declared-delete fixture must really be declared here, or its removal would keep the field instead.
		void ExpectDeclaredHere(const UObject& Value)
		{
			const FOverriddenPropertySet* Overrides = FOverridableManager::Get().GetOverriddenProperties(&Value);
			TestTrue(FString::Printf(TEXT("'%s' is declared here."), *Value.GetName()), VerseFields::IsFieldDeclaredHere(Value));
			TestTrue(FString::Printf(TEXT("'%s' has no override set, or one that says it was added."), *Value.GetName()),
				Overrides == nullptr || Overrides->WasAdded());
			AddInfo(FString::Printf(TEXT("'%s' override set: %s."), *Value.GetName(),
				Overrides == nullptr ? TEXT("absent, so treated as declared") : (Overrides->WasAdded() ? TEXT("WasAdded") : TEXT("inherited"))));
		}

		static FString TestMountContentDir()
		{
			return FPaths::ProjectIntermediateDir() / TEXT("SceneGraphTestsAutomation/");
		}

		// A placed prefab instance whose component and owned entity come from the prefab, with both fields resolved.
		struct FInheritedFixture
		{
			verse::entity* Instance = nullptr;
			verse::transform_component* Component = nullptr;
			verse::entity* OwnedEntity = nullptr;
			FTedsRowHandle InstanceRow;
			FTedsRowHandle ComponentRow;
			FTedsRowHandle OwnedEntityRow;
			FTedsRowHandle ComponentFieldRow;
			FTedsRowHandle OwnedEntityFieldRow;
		};

		bool CreateInheritedFixture(FInheritedFixture& Out)
		{
			const FString ClassName = FString::Printf(TEXT("InheritedOwner_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
			UEntityPrefab* Prefab = UE::SceneGraphUtil::CreatePrefabOfType(
				verse::entity::StaticClass(), ClassName, FString::Printf(TEXT("/SceneGraphTests/VerseFieldAdoptionGate/%s"), *ClassName));
			if (!TestNotNull(TEXT("The prefab was created."), Prefab))
			{
				return false;
			}
			Assets.Add(Prefab);
			if (!TestNotNull(TEXT("The prefab has a generated class."), Prefab->GeneratedClass.Get()))
			{
				return false;
			}

			verse::entity* PrefabDefault = CastChecked<verse::entity>(Prefab->GeneratedClass->GetDefaultObject());
			verse::transform_component* DeclaredComponent = FEntityAutomationAccess::CreateComponent<verse::transform_component>(PrefabDefault);
			verse::entity* DeclaredEntity = FEntityAutomationAccess::CreateEntity(PrefabDefault, verse::entity::StaticClass());
			if (!TestNotNull(TEXT("The prefab declares a component."), DeclaredComponent)
				|| !TestNotNull(TEXT("The prefab declares an owned entity."), DeclaredEntity))
			{
				return false;
			}

			{
				FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
				Out.Instance = UE::SceneGraphUtil::CreateEntity(
					UE::SceneGraphUtil::FCreateEntityParams(TestContext->TestWorld.Get(), Prefab->GeneratedClass.Get()));
			}
			if (!TestNotNull(TEXT("The prefab was placed in the level."), Out.Instance))
			{
				return false;
			}
			Out.Component = Out.Instance->GetComponentByType<verse::transform_component>();
			Out.OwnedEntity = FindObject<verse::entity>(Out.Instance, *DeclaredEntity->GetName());
			if (!TestNotNull(TEXT("The instance has the prefab's component."), Out.Component)
				|| !TestNotNull(TEXT("The instance has the prefab's owned entity."), Out.OwnedEntity))
			{
				return false;
			}
			if (!TestFalse(TEXT("The placed component is inherited."), VerseFields::IsFieldDeclaredHere(*Out.Component))
				|| !TestFalse(TEXT("The placed owned entity is inherited."), VerseFields::IsFieldDeclaredHere(*Out.OwnedEntity)))
			{
				return false;
			}

			Out.InstanceRow = FindOrAddCompatibleRow(*Out.Instance);
			Out.ComponentRow = FindOrAddCompatibleRow(*Out.Component);
			Out.OwnedEntityRow = FindOrAddCompatibleRow(*Out.OwnedEntity);
			Out.ComponentFieldRow = ResolveComponentField(Out.InstanceRow, Out.ComponentRow, *Out.Component);
			Out.OwnedEntityFieldRow = ResolveField(Out.InstanceRow, Out.OwnedEntityRow, Out.OwnedEntity->GetFName());
			return Out.ComponentFieldRow != FTedsRowHandle{}
				&& Out.OwnedEntityFieldRow != FTedsRowHandle{}
				&& TestFalse(TEXT("The instance is untagged before any removal."), IsTagged(Out.InstanceRow));
		}

		// An inherited value's removal keeps its field as an absent optional field and tags the owner.
		void ExpectKeptAbsentField(const TCHAR* What, FTedsRowHandle FieldRow, FTedsRowHandle OwnerRow)
		{
			if (!TestTrue(FString::Printf(TEXT("%s keeps the field row."), What), Storage->IsRowAssigned(FieldRow)))
			{
				return;
			}
			ExpectSameRow(*FString::Printf(TEXT("%s leaves the field without a value link"), What), GetValueRow(FieldRow), FTedsRowHandle{});
			ExpectSameRow(*FString::Printf(TEXT("%s leaves the field with its owner"), What), GetOwnerRow(FieldRow), OwnerRow);
			TestTrue(FString::Printf(TEXT("%s tags the owner."), What), IsTagged(OwnerRow));
		}

		// Report-only: replaces OldComponent the way today's replace sites do (destroy, then add) and records what the new value resolved to.
		void ProbeReplace(const TCHAR* What, verse::entity& Owner, FTedsRowHandle OwnerRow, verse::component& OldComponent, FTedsRowHandle OldFieldRow)
		{
			const FString OldName = OldComponent.GetName();
			verse::component* NewComponent = nullptr;
			bUsedTransactions = true;
			{
				const FScopedTransaction Transaction(LOCTEXT("ReplaceComponent", "Replace component"));
				FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
				UE::SceneGraphAPI::DestroyComponent(&Owner, &OldComponent);
				NewComponent = UE::SceneGraphAPI::CreateComponent(&Owner, verse::test_component::StaticClass());
			}
			if (!TestNotNull(TEXT("The replacement component was created."), NewComponent))
			{
				return;
			}
			const FTedsRowHandle NewRow = FindOrAddCompatibleRow(*NewComponent);
			const FTedsRowHandle NewFieldRow = ResolveComponentField(OwnerRow, NewRow, *NewComponent);

			const bool bOldFieldAssigned = Storage->IsRowAssigned(OldFieldRow);
			const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> OldFieldValue = VerseFields::GetFieldValueRow(*Storage, OldFieldRow);
			AddInfo(FString::Printf(
				TEXT("%s replace probe: old '%s' -> new '%s'. Old field %llu is %s, value link %llu. The new value's field %llu is %s. ")
				TEXT("The owner has %d field(s) for the new value, is %s, and the new field's Read is %s."),
				What, *OldName, *NewComponent->GetName(),
				OldFieldRow.AsNumber(), bOldFieldAssigned ? TEXT("assigned") : TEXT("destroyed"),
				OldFieldValue.HasValue() ? OldFieldValue.GetValue().AsNumber() : 0ull,
				NewFieldRow.AsNumber(), NewFieldRow == OldFieldRow ? TEXT("the SAME row") : TEXT("a NEW row"),
				CountFieldsForValue(OwnerRow, NewRow), IsTagged(OwnerRow) ? TEXT("tagged") : TEXT("untagged"),
				IsReadInternal(NewFieldRow) ? TEXT("Internal") : TEXT("not Internal")));
		}

		// Counts the fields OwnerRow owns whose value is ValueRow.
		int32 CountFieldsForValue(FTedsRowHandle OwnerRow, FTedsRowHandle ValueRow)
		{
			const RelationTypeHandle VerseFieldOfHandle = Storage->FindRelationType(FName("VerseEntityFields.VerseFieldOf"));
			if (VerseFieldOfHandle == InvalidRelationTypeHandle)
			{
				AddError(TEXT("Expected the VerseFieldOf relation to be registered."));
				return INDEX_NONE;
			}
			int32 Count = 0;
			Storage->ForEachRelationSubject(VerseFieldOfHandle, OwnerRow,
				[this, ValueRow, &Count](RowHandle FieldRow)
				{
					const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> Value = VerseFields::GetFieldValueRow(*Storage, FieldRow);
					if (Value.HasValue() && Value.GetValue() == ValueRow)
					{
						++Count;
					}
				});
			return Count;
		}

		// Counts the fields ValueRow is the value of, under any owner.
		int32 CountFieldsOfValue(FTedsRowHandle ValueRow)
		{
			const RelationTypeHandle VerseFieldValueOfHandle = Storage->FindRelationType(FName("VerseEntityFields.VerseFieldValueOf"));
			if (VerseFieldValueOfHandle == InvalidRelationTypeHandle)
			{
				AddError(TEXT("Expected the VerseFieldValueOf relation to be registered."));
				return INDEX_NONE;
			}
			int32 Count = 0;
			Storage->ForEachRelationObject(VerseFieldValueOfHandle, ValueRow,
				[&Count](RowHandle)
				{
					++Count;
				});
			return Count;
		}

		// Same writes as the editor's ApplyAccess for Read, which isn't exported to this module.
		void AuthorReadInternal(UBaseVerseSubobject* Value, FTedsRowHandle FieldRow)
		{
			bUsedTransactions = true;
			const FScopedTransaction Transaction(LOCTEXT("SetFieldAccess", "Set Field Access"));
			Value->Modify();
			const TValueOrError<void, UE::UnifiedError::FError> SetResult =
				VerseFields::SetFieldAccess(*Storage, FieldRow, VerseFields::EVerseFieldAccessVerb::Read, EVerseAccessLevel::Internal);
			TestTrue(TEXT("The declaring field accepts read access."), SetResult.HasValue());
			UE::SceneGraphAPI::EditOwningFieldAccessSpecifier(Value, FVerseAccessSpecifier(EVerseAccessLevel::Internal));
		}

		bool IsReadInternal(FTedsRowHandle FieldRow)
		{
			const TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> Access =
				VerseFields::GetFieldAccess(*Storage, FieldRow, VerseFields::EVerseFieldAccessVerb::Read);
			return Access.HasValue() && Access.GetValue() == EVerseAccessLevel::Internal;
		}

		bool IsTagged(FTedsRowHandle Row)
		{
			return Storage->HasColumns(Row, MakeArrayView(&OrphansTagType, 1));
		}

		// The reparent fixture: Child under ParentA with Read=Internal authored on its field, and a second root entity ParentB.
		struct FReparentFixture
		{
			verse::entity* ParentA = nullptr;
			verse::entity* ParentB = nullptr;
			verse::entity* Child = nullptr;
			ALevelEntity* LevelEntityActor = nullptr;
			FTedsRowHandle ParentARow;
			FTedsRowHandle ParentBRow;
			FTedsRowHandle ChildRow;
			FTedsRowHandle OriginalFieldRow;
		};

		bool CreateReparentFixture(FReparentFixture& Out)
		{
			if (!CreateEntityPair(Out.ParentA, Out.Child, Out.ParentARow, Out.ChildRow))
			{
				return false;
			}
			{
				FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
				Out.ParentB = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(TestContext->TestWorld.Get()));
			}
			if (!TestNotNull(TEXT("A second parent entity was created."), Out.ParentB))
			{
				return false;
			}
			Out.ParentBRow = Compatibility->FindRowWithCompatibleObject(Out.ParentB);
			Out.LevelEntityActor = ALevelEntity::GetLevelEntityActor(Out.Child);
			if (!TestTrue(TEXT("The second parent entity has an assigned compatibility row."), Storage->IsRowAssigned(Out.ParentBRow))
				|| !TestNotNull(TEXT("The child belongs to a level entity actor."), Out.LevelEntityActor))
			{
				return false;
			}
			Out.OriginalFieldRow = ResolveField(Out.ParentARow, Out.ChildRow, Out.Child->GetFName());
			if (Out.OriginalFieldRow == FTedsRowHandle{}
				|| !TestTrue(TEXT("The first parent declares the child field."), VerseFields::IsFieldDeclaredHere(*Storage, Out.OriginalFieldRow)))
			{
				return false;
			}
			ExpectDeclaredHere(*Out.Child);
			AuthorReadInternal(Out.Child, Out.OriginalFieldRow);
			return TestTrue(TEXT("The field reads as Internal once authored."), IsReadInternal(Out.OriginalFieldRow));
		}

		// After the child is back under ParentA and resolved again: one new field there with the authored read access.
		void ExpectReseededUnderParentA(const FReparentFixture& Fixture, FTedsRowHandle ParentARow, FTedsRowHandle ChildRow, FTedsRowHandle FieldRow)
		{
			TestTrue(TEXT("The field under the first parent is assigned."), Storage->IsRowAssigned(FieldRow));
			TestEqual(TEXT("The first parent has exactly one field for the child."), CountFieldsForValue(ParentARow, ChildRow), 1);
			TestTrue(TEXT("The field under the first parent reads as Internal."), IsReadInternal(FieldRow));
			TestFalse(TEXT("The original field row is gone."), Storage->IsRowAssigned(Fixture.OriginalFieldRow));
		}

		// Owner rows that the compatibility layer resolves for real entities, assigned now rather than on the next tick.
		bool CreateEntityPair(verse::entity*& OutParent, verse::entity*& OutChild, FTedsRowHandle& OutParentRow, FTedsRowHandle& OutChildRow)
		{
			UWorld* World = TestContext->TestWorld.Get();
			{
				FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
				OutParent = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World));
				OutChild = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetParentEntity(OutParent));
			}
			OutParentRow = Compatibility->FindRowWithCompatibleObject(OutParent);
			OutChildRow = Compatibility->FindRowWithCompatibleObject(OutChild);

			const bool bParentRowAssigned = Storage->IsRowAssigned(OutParentRow);
			const bool bChildRowAssigned = Storage->IsRowAssigned(OutChildRow);
			const bool bChildParented = OutChild->GetParentNative() == OutParent;
			TestTrue(TEXT("The parent entity has an assigned compatibility row."), bParentRowAssigned);
			TestTrue(TEXT("The child entity has an assigned compatibility row."), bChildRowAssigned);
			TestTrue(TEXT("The child entity reports the parent."), bChildParented);
			return bParentRowAssigned && bChildRowAssigned && bChildParented;
		}

	END_DEFINE_SPEC(FVerseFieldAdoptionGateSpec)

	void FVerseFieldAdoptionGateSpec::Define()
	{
		BeforeEach([this]()
		{
			bReady = false;
			if (!FPackageName::MountPointExists(TEXT("/SceneGraphTests/")))
			{
				FPackageName::RegisterMountPoint(TEXT("/SceneGraphTests/"), TestMountContentDir());
				bRegisteredTestMountPoint = true;
			}
			if (!VerseFields::IsEnabled())
			{
				AddError(TEXT("teds.VerseEntityFields.Enable must be 1 for these specs."));
				return;
			}

			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor);
			Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			Compatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
			TestNotNull(TEXT("Expected TEDS to be available."), Storage);
			TestNotNull(TEXT("Expected TEDS compatibility to be available."), Compatibility);
			if (!Storage || !Compatibility)
			{
				return;
			}

			// Staging a row fails unless the field table and both field relations are registered.
			const FTedsRowHandle ProbeRow = VerseFields::AddEntityFieldRowForTesting(*Storage, FTedsRowHandle{}, FTedsRowHandle{}, FName("ReadinessProbe"));
			if (ProbeRow == FTedsRowHandle{})
			{
				AddError(TEXT("Expected the Verse field table and both field relations."));
				return;
			}
			Storage->RemoveRow(ProbeRow);

			OrphansTagType = FindFirstObject<UScriptStruct>(TEXT("VerseFieldMayHaveOrphansTag"), EFindFirstObjectOptions::EnsureIfAmbiguous);
			if (!TestNotNull(TEXT("The may-have-orphans tag type is registered."), OrphansTagType))
			{
				return;
			}
			bReady = true;
		});

		AfterEach([this]()
		{
			// The undo history references objects in the test world, which is destroyed below.
			if (bUsedTransactions && GEditor)
			{
				GEditor->ResetTransaction(LOCTEXT("VerseFieldAdoptionGateTestsCleanup", "Verse field adoption gate spec cleanup"));
			}
			bUsedTransactions = false;

			if (Storage)
			{
				for (const UObject* Object : MappedObjects)
				{
					Storage->RemoveRowMapping(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(Object));
				}
				for (int32 Index = RowsToRemove.Num() - 1; Index >= 0; --Index)
				{
					if (Storage->IsRowAvailable(RowsToRemove[Index]))
					{
						Storage->RemoveRow(RowsToRemove[Index]);
					}
				}
			}
			MappedObjects.Empty();
			RowsToRemove.Empty();

			for (UObject* Object : RootedObjects)
			{
				Object->RemoveFromRoot();
			}
			RootedObjects.Empty();

			TestContext.Reset();
			if (!Assets.IsEmpty())
			{
				ObjectTools::ForceDeleteObjects(Assets, false);
			}
			Assets.Empty();
			if (bRegisteredTestMountPoint)
			{
				FPackageName::UnRegisterMountPoint(TEXT("/SceneGraphTests/"), TestMountContentDir());
				bRegisteredTestMountPoint = false;
			}
			Storage = nullptr;
			Compatibility = nullptr;
		});

		It("ReturnsTheFieldTheValueIsAlreadyLinkedTo", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const FTedsRowHandle OwnerRow = AddObjectRow();
			const FTedsRowHandle ValueRow = AddObjectRow();

			const FTedsRowHandle FieldRow = ResolveField(OwnerRow, ValueRow, FName("A"));
			const FTedsRowHandle SecondResolve = ResolveField(OwnerRow, ValueRow, FName("A"));
			ExpectSameRow(TEXT("Resolving a linked value again returns its field"), SecondResolve, FieldRow);
			ExpectLinked(TEXT("The field keeps its links"), FieldRow, OwnerRow, ValueRow);
			TestEqual(TEXT("The owner has a single field."), VerseFields::RemoveFieldRowsOwnedBy(*Storage, OwnerRow), 1);
		});

		It("DoesNotAdoptAnUntaggedCleanUpOrphan", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const FTedsRowHandle OwnerRow = AddObjectRow();
			const FTedsRowHandle OldValueRow = AddObjectRow();
			const FTedsRowHandle FieldRow = ResolveField(OwnerRow, OldValueRow, FName("A"));
			RemoveValueRow(FieldRow, OldValueRow);

			const FTedsRowHandle NewValueRow = AddObjectRow();
			const FTedsRowHandle Resolved = ResolveField(OwnerRow, NewValueRow, FName("A"));
			ExpectNewRow(TEXT("An untagged owner creates a new field"), Resolved, FieldRow);
			ExpectLinked(TEXT("The new field"), Resolved, OwnerRow, NewValueRow);
			ExpectSameRow(TEXT("The orphan stays unlinked"), GetValueRow(FieldRow), FTedsRowHandle{});
			ExpectSameRow(TEXT("The orphan keeps its owner"), GetOwnerRow(FieldRow), OwnerRow);
		});

		It("RemoveFieldValueDestroysADeclaredField", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const FTedsRowHandle OwnerRow = AddObjectRow();
			UObject& Value = NewValueObject();
			const FTedsRowHandle ValueRow = AddObjectRow(Value);
			const FTedsRowHandle FieldRow = ResolveField(OwnerRow, ValueRow, FName("A"));
			ExpectDeclaredHere(Value);

			TestTrue(TEXT("The declared value's field is destroyed."),
				VerseFields::RemoveFieldValue(*Storage, ValueRow, Value) == VerseFields::ERemovedFieldValue::FieldDestroyed);
			TestFalse(TEXT("The field row is gone."), Storage->IsRowAssigned(FieldRow));
			ExpectSameRow(TEXT("The value has no field"), VerseFields::FindFieldRowForValue(*Storage, ValueRow), FTedsRowHandle{});
			TestFalse(TEXT("The owner isn't tagged for an orphan scan."), Storage->HasColumns(OwnerRow, MakeArrayView(&OrphansTagType, 1)));
			TestTrue(TEXT("A second removal finds nothing."),
				VerseFields::RemoveFieldValue(*Storage, ValueRow, Value) == VerseFields::ERemovedFieldValue::NoField);

			const FTedsRowHandle Resolved = ResolveField(OwnerRow, ValueRow, FName("A"));
			ExpectNewRow(TEXT("Resolving the value again creates a new field"), Resolved, FieldRow);
			ExpectLinked(TEXT("The new field"), Resolved, OwnerRow, ValueRow);
		});

		It("ANewSameNamedValueGetsANewFieldAfterRemoval", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const FTedsRowHandle OwnerRow = AddObjectRow();
			UObject& OldValue = NewValueObject();
			const FTedsRowHandle OldValueRow = AddObjectRow(OldValue);
			const FTedsRowHandle FieldRow = ResolveField(OwnerRow, OldValueRow, FName("A"));
			ExpectDeclaredHere(OldValue);
			VerseFields::RemoveFieldValue(*Storage, OldValueRow, OldValue);

			ExpectNoFieldNamed(TEXT("A same-named value under a tagged owner"), OwnerRow, FName("A"), FieldRow);
			ExpectSameRow(TEXT("The old value stays unlinked"), VerseFields::FindFieldRowForValue(*Storage, OldValueRow), FTedsRowHandle{});
		});

		It("ReinstanceWithNoReplacementDestroysTheField", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const FTedsRowHandle OwnerRow = AddObjectRow();
			UObject& OldValue = NewValueObject();
			const FTedsRowHandle OldValueRow = AddMappedObjectRow(OldValue);
			if (OldValueRow == FTedsRowHandle{})
			{
				return;
			}
			const FTedsRowHandle FieldRow = ResolveField(OwnerRow, OldValueRow, FName("A"));
			ExpectDeclaredHere(OldValue);

			TMap<UObject*, UObject*> OldToNew;
			OldToNew.Add(&OldValue, nullptr);
			VerseFields::OnObjectsReinstancedForVerseRows(OldToNew);

			TestFalse(TEXT("A value reinstanced to nothing loses its field row."), Storage->IsRowAssigned(FieldRow));
			TestFalse(TEXT("The owner isn't tagged for an orphan scan."), Storage->HasColumns(OwnerRow, MakeArrayView(&OrphansTagType, 1)));
		});

		It("AdoptsACleanUpOrphanAfterAnExplicitMark", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const FTedsRowHandle OwnerRow = AddObjectRow();
			const FTedsRowHandle OldValueRow = AddObjectRow();
			const FTedsRowHandle FieldRow = ResolveField(OwnerRow, OldValueRow, FName("A"));
			RemoveValueRow(FieldRow, OldValueRow);

			VerseFields::MarkFieldOwnerMayHaveOrphans(*Storage, OwnerRow);
			const FTedsRowHandle NewValueRow = AddObjectRow();
			const FTedsRowHandle Resolved = ResolveField(OwnerRow, NewValueRow, FName("A"));
			ExpectSameRow(TEXT("A marked owner adopts its orphan"), Resolved, FieldRow);
			ExpectLinked(TEXT("The adopted field"), FieldRow, OwnerRow, NewValueRow);
		});

		It("ClearsTheTagOnceEveryFieldIsLinked", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const FTedsRowHandle OwnerRow = AddObjectRow();
			const FTedsRowHandle ValueRowA = AddObjectRow();
			const FTedsRowHandle ValueRowB = AddObjectRow();
			const FTedsRowHandle FieldRowA = ResolveField(OwnerRow, ValueRowA, FName("A"));
			const FTedsRowHandle FieldRowB = ResolveField(OwnerRow, ValueRowB, FName("B"));

			RemoveValueRow(FieldRowA, ValueRowA);
			VerseFields::MarkFieldOwnerMayHaveOrphans(*Storage, OwnerRow);
			const FTedsRowHandle NewValueRowA = AddObjectRow();
			ExpectSameRow(TEXT("A's orphan is adopted after the mark"), ResolveField(OwnerRow, NewValueRowA, FName("A")), FieldRowA);
			TestFalse(TEXT("Every field is linked, so the tag is cleared."), Storage->HasColumns(OwnerRow, MakeArrayView(&OrphansTagType, 1)));

			RemoveValueRow(FieldRowB, ValueRowB);
			const FTedsRowHandle NewValueRowB = AddObjectRow();
			const FTedsRowHandle Resolved = ResolveField(OwnerRow, NewValueRowB, FName("B"));
			ExpectNewRow(TEXT("With the tag cleared, B's CleanUp orphan is not adopted"), Resolved, FieldRowB);
			ExpectLinked(TEXT("The new B field"), Resolved, OwnerRow, NewValueRowB);
			ExpectLinked(TEXT("A stays linked"), FieldRowA, OwnerRow, NewValueRowA);
		});

		It("KeepsTheTagWhileAnotherFieldIsUnlinked", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const FTedsRowHandle OwnerRow = AddObjectRow();
			const FTedsRowHandle ValueRowA = AddObjectRow();
			const FTedsRowHandle ValueRowB = AddObjectRow();
			const FTedsRowHandle FieldRowA = ResolveField(OwnerRow, ValueRowA, FName("A"));
			const FTedsRowHandle FieldRowB = ResolveField(OwnerRow, ValueRowB, FName("B"));

			RemoveValueRow(FieldRowA, ValueRowA);
			RemoveValueRow(FieldRowB, ValueRowB);
			VerseFields::MarkFieldOwnerMayHaveOrphans(*Storage, OwnerRow);
			const FTedsRowHandle NewValueRowA = AddObjectRow();
			ExpectSameRow(TEXT("A's orphan is adopted after the mark"), ResolveField(OwnerRow, NewValueRowA, FName("A")), FieldRowA);
			TestTrue(TEXT("B is still unlinked, so the tag stays."), Storage->HasColumns(OwnerRow, MakeArrayView(&OrphansTagType, 1)));

			const FTedsRowHandle NewValueRowB = AddObjectRow();
			const FTedsRowHandle Resolved = ResolveField(OwnerRow, NewValueRowB, FName("B"));
			ExpectSameRow(TEXT("B is still adoptable after A relinked"), Resolved, FieldRowB);
			ExpectLinked(TEXT("The adopted B field"), FieldRowB, OwnerRow, NewValueRowB);
		});

		It("PostEditUndoMarksTheEntityRow", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			verse::entity* Parent = nullptr;
			verse::entity* Child = nullptr;
			FTedsRowHandle ParentRow;
			FTedsRowHandle ChildRow;
			if (!CreateEntityPair(Parent, Child, ParentRow, ChildRow))
			{
				return;
			}

			// Shows the owner is untagged before the undo, so the adoption below is down to PostEditUndo.
			const FTedsRowHandle ControlValueRow = AddObjectRow();
			const FTedsRowHandle ControlFieldRow = ResolveField(ParentRow, ControlValueRow, FName("UndoControl"));
			RemoveValueRow(ControlFieldRow, ControlValueRow);
			ExpectNewRow(TEXT("Before the undo the owner adopts nothing"),
				ResolveField(ParentRow, AddObjectRow(), FName("UndoControl")), ControlFieldRow);

			const FTedsRowHandle OldValueRow = AddObjectRow();
			const FTedsRowHandle FieldRow = ResolveField(ParentRow, OldValueRow, FName("UndoA"));
			RemoveValueRow(FieldRow, OldValueRow);

			Parent->PostEditUndo();
			const FTedsRowHandle NewValueRow = AddObjectRow();
			const FTedsRowHandle Resolved = ResolveField(ParentRow, NewValueRow, FName("UndoA"));
			ExpectSameRow(TEXT("After the entity's undo its orphan is adopted"), Resolved, FieldRow);
			ExpectLinked(TEXT("The adopted field"), FieldRow, ParentRow, NewValueRow);
		});

		It("PostEditUndoMarksTheParentEntityRow", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			verse::entity* Parent = nullptr;
			verse::entity* Child = nullptr;
			FTedsRowHandle ParentRow;
			FTedsRowHandle ChildRow;
			if (!CreateEntityPair(Parent, Child, ParentRow, ChildRow))
			{
				return;
			}

			const FTedsRowHandle ControlValueRow = AddObjectRow();
			const FTedsRowHandle ControlFieldRow = ResolveField(ParentRow, ControlValueRow, FName("UndoControl"));
			RemoveValueRow(ControlFieldRow, ControlValueRow);
			ExpectNewRow(TEXT("Before the undo the parent adopts nothing"),
				ResolveField(ParentRow, AddObjectRow(), FName("UndoControl")), ControlFieldRow);

			const FTedsRowHandle OldValueRow = AddObjectRow();
			const FTedsRowHandle FieldRow = ResolveField(ParentRow, OldValueRow, FName("UndoA"));
			RemoveValueRow(FieldRow, OldValueRow);

			Child->PostEditUndo();
			const FTedsRowHandle NewValueRow = AddObjectRow();
			const FTedsRowHandle Resolved = ResolveField(ParentRow, NewValueRow, FName("UndoA"));
			ExpectSameRow(TEXT("After the child's undo the parent's orphan is adopted"), Resolved, FieldRow);
			ExpectLinked(TEXT("The adopted field"), FieldRow, ParentRow, NewValueRow);
		});

		It("ReinstanceParkingMarksTheOwner", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			const FTedsRowHandle OwnerRow = AddObjectRow();
			UObject& OldValue = NewValueObject();
			UObject& NewValue = NewValueObject();
			const FTedsRowHandle OldValueRow = AddMappedObjectRow(OldValue);
			const FTedsRowHandle NewValueRow = AddMappedObjectRow(NewValue);
			const FTedsRowHandle ValueRowB = AddObjectRow();
			if (OldValueRow == FTedsRowHandle{} || NewValueRow == FTedsRowHandle{})
			{
				return;
			}
			const FTedsRowHandle ParkedFieldRow = ResolveField(OwnerRow, OldValueRow, FName("A"));
			const FTedsRowHandle FieldRowB = ResolveField(OwnerRow, ValueRowB, FName("B"));
			RemoveValueRow(FieldRowB, ValueRowB);

			// B's orphan is relinked through the tag that parking A sets, so the parked field itself is never name-scanned.
			TMap<UObject*, UObject*> OldToNew;
			OldToNew.Add(&OldValue, &NewValue);
			VerseFields::OnObjectsReinstancedForVerseRows(OldToNew);
			ExpectSameRow(TEXT("Parking drops the old value link"), GetValueRow(ParkedFieldRow), FTedsRowHandle{});

			const FTedsRowHandle NewValueRowB = AddObjectRow();
			ExpectSameRow(TEXT("After parking the owner adopts B's orphan"), ResolveField(OwnerRow, NewValueRowB, FName("B")), FieldRowB);
			ExpectLinked(TEXT("The adopted B field"), FieldRowB, OwnerRow, NewValueRowB);

			ExpectSameRow(TEXT("The new value claims the parked field"), ResolveField(OwnerRow, NewValueRow, FName("A")), ParkedFieldRow);
			ExpectLinked(TEXT("The claimed field"), ParkedFieldRow, OwnerRow, NewValueRow);
		});

		It("RelinkClearsPendingReinstancingState", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			// The column lives in a private header, so it is looked up by reflection.
			const UScriptStruct* PendingColumnType = FindFirstObject<UScriptStruct>(TEXT("VerseFieldPendingReinstancingColumn"), EFindFirstObjectOptions::EnsureIfAmbiguous);
			if (!TestNotNull(TEXT("The pending reinstancing column type is registered."), PendingColumnType))
			{
				return;
			}

			const FTedsRowHandle OwnerRow = AddObjectRow();
			UObject& OldValue = NewValueObject();
			UObject& NewValue = NewValueObject();
			const FTedsRowHandle OldValueRow = AddMappedObjectRow(OldValue);
			const FTedsRowHandle ReservedRow = AddMappedObjectRow(NewValue);
			if (OldValueRow == FTedsRowHandle{} || ReservedRow == FTedsRowHandle{})
			{
				return;
			}
			const FTedsRowHandle FieldRow = ResolveField(OwnerRow, OldValueRow, FName("A"));

			TMap<UObject*, UObject*> OldToNew;
			OldToNew.Add(&OldValue, &NewValue);
			VerseFields::OnObjectsReinstancedForVerseRows(OldToNew);

			const FMapKeyView PendingKey(ReservedRow.AsNumber());
			const FName PendingDomain(TEXT("VerseFieldPending"));
			TestTrue(TEXT("Parking adds the pending column."), Storage->HasColumns(FieldRow, MakeArrayView(&PendingColumnType, 1)));
			ExpectSameRow(TEXT("Parking maps the field under the reserved row"), Storage->LookupMappedRow(PendingDomain, PendingKey), FieldRow);

			// A same-named value other than the reserved one adopts the parked field by name scan.
			const FTedsRowHandle OtherValueRow = AddObjectRow();
			const FTedsRowHandle Resolved = ResolveField(OwnerRow, OtherValueRow, FName("A"));
			ExpectSameRow(TEXT("The same-named value adopts the parked field"), Resolved, FieldRow);
			ExpectLinked(TEXT("The adopted field"), FieldRow, OwnerRow, OtherValueRow);
			TestFalse(TEXT("Adoption drops the pending column."), Storage->HasColumns(FieldRow, MakeArrayView(&PendingColumnType, 1)));
			ExpectSameRow(TEXT("Adoption drops the pending mapping"), Storage->LookupMappedRow(PendingDomain, PendingKey), FTedsRowHandle{});
		});

		It("RemovingAComponentDestroysItsField", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			verse::entity* Parent = nullptr;
			verse::entity* Child = nullptr;
			FTedsRowHandle ParentRow;
			FTedsRowHandle ChildRow;
			if (!CreateEntityPair(Parent, Child, ParentRow, ChildRow))
			{
				return;
			}
			verse::transform_component* Component = CreateComponentWithRow(*Parent);
			if (!TestNotNull(TEXT("A component was added to the owner."), Component))
			{
				return;
			}
			ExpectDeclaredHere(*Component);
			const FName ComponentName = Component->GetFName();
			const FTedsRowHandle ComponentRow = FindOrAddCompatibleRow(*Component);
			const FTedsRowHandle FieldRow = ResolveComponentField(ParentRow, ComponentRow, *Component);
			if (FieldRow == FTedsRowHandle{})
			{
				return;
			}
			TestFalse(TEXT("The owner is untagged before the removal."), Storage->HasColumns(ParentRow, MakeArrayView(&OrphansTagType, 1)));

			TestTrue(TEXT("The component is removed."), UE::SceneGraphAPI::RemoveComponent(Parent, Component));
			TestFalse(TEXT("Removing the component destroys its field row."), Storage->IsRowAssigned(FieldRow));
			TestFalse(TEXT("The removal doesn't tag the owner."), Storage->HasColumns(ParentRow, MakeArrayView(&OrphansTagType, 1)));
			ExpectNoFieldNamed(TEXT("The owner keeps no field for the removed component"), ParentRow, ComponentName, FieldRow);
		});

		It("RemovingAnOwnedEntityDestroysItsField", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			verse::entity* Parent = nullptr;
			verse::entity* Child = nullptr;
			FTedsRowHandle ParentRow;
			FTedsRowHandle ChildRow;
			if (!CreateEntityPair(Parent, Child, ParentRow, ChildRow))
			{
				return;
			}
			ExpectDeclaredHere(*Child);
			const FName ChildName = Child->GetFName();
			const FTedsRowHandle FieldRow = ResolveField(ParentRow, ChildRow, ChildName);
			if (FieldRow == FTedsRowHandle{})
			{
				return;
			}
			TestFalse(TEXT("The owner is untagged before the removal."), Storage->HasColumns(ParentRow, MakeArrayView(&OrphansTagType, 1)));

			TestTrue(TEXT("The owned entity is removed."), UE::SceneGraphAPI::RemoveOwnedEntity(Parent, Child));
			TestFalse(TEXT("Removing the owned entity destroys its field row."), Storage->IsRowAssigned(FieldRow));
			ExpectSameRow(TEXT("The removed entity has no field"), VerseFields::FindFieldRowForValue(*Storage, ChildRow), FTedsRowHandle{});
			TestFalse(TEXT("The removal doesn't tag the owner."), Storage->HasColumns(ParentRow, MakeArrayView(&OrphansTagType, 1)));
			ExpectNoFieldNamed(TEXT("The owner keeps no field for the removed entity"), ParentRow, ChildName, FieldRow);
		});

		It("UndoOfAComponentRemovalReseedsReadAccess", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			if (!TestNotNull(TEXT("The editor is available for transactions."), GEditor))
			{
				return;
			}
			verse::entity* Parent = nullptr;
			verse::entity* Child = nullptr;
			FTedsRowHandle ParentRow;
			FTedsRowHandle ChildRow;
			if (!CreateEntityPair(Parent, Child, ParentRow, ChildRow))
			{
				return;
			}
			verse::transform_component* Component = CreateComponentWithRow(*Parent);
			if (!TestNotNull(TEXT("A component was added to the owner."), Component))
			{
				return;
			}
			ExpectDeclaredHere(*Component);
			const FTedsRowHandle ComponentRow = FindOrAddCompatibleRow(*Component);
			const FTedsRowHandle FieldRow = ResolveComponentField(ParentRow, ComponentRow, *Component);
			if (FieldRow == FTedsRowHandle{})
			{
				return;
			}
			if (!TestTrue(TEXT("The owner declares the component field."), VerseFields::IsFieldDeclaredHere(*Storage, FieldRow)))
			{
				return;
			}

			// Same writes as the editor's ApplyAccess for Read, which isn't exported to this module.
			bUsedTransactions = true;
			{
				const FScopedTransaction Transaction(LOCTEXT("SetFieldAccess", "Set Field Access"));
				Component->Modify();
				const TValueOrError<void, UE::UnifiedError::FError> SetResult =
					VerseFields::SetFieldAccess(*Storage, FieldRow, VerseFields::EVerseFieldAccessVerb::Read, EVerseAccessLevel::Internal);
				TestTrue(TEXT("The declaring field accepts read access."), SetResult.HasValue());
				UE::SceneGraphAPI::EditOwningFieldAccessSpecifier(Component, FVerseAccessSpecifier(EVerseAccessLevel::Internal));
			}
			const TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> AuthoredAccess =
				VerseFields::GetFieldAccess(*Storage, FieldRow, VerseFields::EVerseFieldAccessVerb::Read);
			TestTrue(TEXT("The field reads as Internal once authored."), AuthoredAccess.HasValue() && AuthoredAccess.GetValue() == EVerseAccessLevel::Internal);

			{
				const FScopedTransaction Transaction(LOCTEXT("RemoveComponent", "Remove Component"));
				TestTrue(TEXT("The component is destroyed the way the editor removes it."), UE::SceneGraphAPI::DestroyComponent(Parent, Component));
			}
			TestFalse(TEXT("Removing the component destroys its field row."), Storage->IsRowAssigned(FieldRow));
			TestFalse(TEXT("The removal doesn't tag the owner."), Storage->HasColumns(ParentRow, MakeArrayView(&OrphansTagType, 1)));

			{
				FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
				TestTrue(TEXT("The removal is undone."), GEditor->UndoTransaction());
			}
			if (!TestTrue(TEXT("Undo brings the component back on its owner."), IsValid(Component) && Component->GetEntity() == Parent))
			{
				return;
			}
			const TOptional<EVerseAccessLevel> RestoredSpecifier = UE::AccessSpecifier::GetOwningFieldAccessSpecifier(Component).GetAccess();
			TestTrue(TEXT("The undone component brings its read access specifier back."),
				RestoredSpecifier.IsSet() && RestoredSpecifier.GetValue() == EVerseAccessLevel::Internal);

			const FTedsRowHandle RestoredComponentRow = FindOrAddCompatibleRow(*Component);
			const FTedsRowHandle RestoredFieldRow = ResolveComponentField(ParentRow, RestoredComponentRow, *Component);
			if (RestoredFieldRow == FTedsRowHandle{})
			{
				return;
			}
			ExpectNewRow(TEXT("Resolution after undo creates a new field"), RestoredFieldRow, FieldRow);
			const TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> RestoredAccess =
				VerseFields::GetFieldAccess(*Storage, RestoredFieldRow, VerseFields::EVerseFieldAccessVerb::Read);
			TestTrue(TEXT("The new field has the authored read access."), RestoredAccess.HasValue() && RestoredAccess.GetValue() == EVerseAccessLevel::Internal);
		});
		It("ReparentBackReseedsReadAccess", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			if (!TestNotNull(TEXT("The editor is available for transactions."), GEditor))
			{
				return;
			}
			FReparentFixture Fixture;
			if (!CreateReparentFixture(Fixture))
			{
				return;
			}

			Fixture.LevelEntityActor->SetEntityParent(Fixture.Child, Fixture.ParentB);
			if (!TestTrue(TEXT("The child moved under the second parent."), Fixture.Child->GetParentNative() == Fixture.ParentB))
			{
				return;
			}
			TestFalse(TEXT("Moving the child away destroys the first parent's field."), Storage->IsRowAssigned(Fixture.OriginalFieldRow));
			const FTedsRowHandle FieldRowUnderB = ResolveField(Fixture.ParentBRow, Fixture.ChildRow, Fixture.Child->GetFName());

			Fixture.LevelEntityActor->SetEntityParent(Fixture.Child, Fixture.ParentA);
			if (!TestTrue(TEXT("The child moved back under the first parent."), Fixture.Child->GetParentNative() == Fixture.ParentA))
			{
				return;
			}
			TestFalse(TEXT("Moving the child back destroys the second parent's field."), Storage->IsRowAssigned(FieldRowUnderB));
			const FTedsRowHandle FieldRowUnderA = ResolveField(Fixture.ParentARow, Fixture.ChildRow, Fixture.Child->GetFName());
			ExpectReseededUnderParentA(Fixture, Fixture.ParentARow, Fixture.ChildRow, FieldRowUnderA);
			TestEqual(TEXT("The second parent has no field for the child."), CountFieldsForValue(Fixture.ParentBRow, Fixture.ChildRow), 0);
			TestFalse(TEXT("The reparent doesn't tag the first parent."), IsTagged(Fixture.ParentARow));
		});

		It("UndoOfReparentReseedsReadAccess", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			if (!TestNotNull(TEXT("The editor is available for transactions."), GEditor))
			{
				return;
			}
			FReparentFixture Fixture;
			if (!CreateReparentFixture(Fixture))
			{
				return;
			}

			// Same steps as the Reparent Entity workflow spec.
			{
				const FScopedTransaction Transaction(LOCTEXT("ReparentEntity", "Reparent Entity"));
				Fixture.LevelEntityActor->Modify();
				Fixture.Child->Modify();
				Fixture.LevelEntityActor->SetEntityParent(Fixture.Child, Fixture.ParentB);
			}
			if (!TestTrue(TEXT("The child moved under the second parent."), Fixture.Child->GetParentNative() == Fixture.ParentB))
			{
				return;
			}
			TestFalse(TEXT("Moving the child away destroys the first parent's field."), Storage->IsRowAssigned(Fixture.OriginalFieldRow));
			TestFalse(TEXT("The reparent doesn't tag the first parent."), IsTagged(Fixture.ParentARow));
			const FTedsRowHandle FieldRowUnderB = ResolveField(Fixture.ParentBRow, Fixture.ChildRow, Fixture.Child->GetFName());

			{
				FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
				TestTrue(TEXT("The reparent is undone."), GEditor->UndoTransaction());
			}
			if (!TestTrue(TEXT("Undo puts the child back under the first parent."), Fixture.Child->GetParentNative() == Fixture.ParentA))
			{
				return;
			}
			const FTedsRowHandle ParentARow = FindOrAddCompatibleRow(*Fixture.ParentA);
			const FTedsRowHandle ChildRow = FindOrAddCompatibleRow(*Fixture.Child);
			const FTedsRowHandle FieldRowUnderA = ResolveField(ParentARow, ChildRow, Fixture.Child->GetFName());
			ExpectReseededUnderParentA(Fixture, ParentARow, ChildRow, FieldRowUnderA);
			// PostEditUndo tags the first parent; resolution clears it once every field is linked.
			TestFalse(TEXT("The first parent is untagged after resolution."), IsTagged(ParentARow));
			TestEqual(TEXT("The second parent has no field for the child."), CountFieldsForValue(Fixture.ParentBRow, ChildRow), 0);
			TestFalse(TEXT("The second parent's field from before the undo is gone."), Storage->IsRowAssigned(FieldRowUnderB));
			TestEqual(TEXT("The child is the value of exactly one field."), CountFieldsOfValue(ChildRow), 1);
		});

		It("RedoOfReparentLeavesOneField", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			if (!TestNotNull(TEXT("The editor is available for transactions."), GEditor))
			{
				return;
			}
			FReparentFixture Fixture;
			if (!CreateReparentFixture(Fixture))
			{
				return;
			}

			{
				const FScopedTransaction Transaction(LOCTEXT("ReparentEntity", "Reparent Entity"));
				Fixture.LevelEntityActor->Modify();
				Fixture.Child->Modify();
				Fixture.LevelEntityActor->SetEntityParent(Fixture.Child, Fixture.ParentB);
			}
			if (!TestTrue(TEXT("The child moved under the second parent."), Fixture.Child->GetParentNative() == Fixture.ParentB))
			{
				return;
			}
			ResolveField(Fixture.ParentBRow, Fixture.ChildRow, Fixture.Child->GetFName());

			{
				FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
				TestTrue(TEXT("The reparent is undone."), GEditor->UndoTransaction());
			}
			if (!TestTrue(TEXT("Undo puts the child back under the first parent."), Fixture.Child->GetParentNative() == Fixture.ParentA))
			{
				return;
			}
			ResolveField(FindOrAddCompatibleRow(*Fixture.ParentA), FindOrAddCompatibleRow(*Fixture.Child), Fixture.Child->GetFName());

			{
				FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
				TestTrue(TEXT("The reparent is redone."), GEditor->RedoTransaction());
			}
			if (!TestTrue(TEXT("Redo moves the child under the second parent again."), Fixture.Child->GetParentNative() == Fixture.ParentB))
			{
				return;
			}
			const FTedsRowHandle ParentARow = FindOrAddCompatibleRow(*Fixture.ParentA);
			const FTedsRowHandle ParentBRow = FindOrAddCompatibleRow(*Fixture.ParentB);
			const FTedsRowHandle ChildRow = FindOrAddCompatibleRow(*Fixture.Child);
			const FTedsRowHandle FieldRowUnderB = ResolveField(ParentBRow, ChildRow, Fixture.Child->GetFName());
			if (FieldRowUnderB == FTedsRowHandle{})
			{
				return;
			}
			TestEqual(TEXT("The child is the value of exactly one field."), CountFieldsOfValue(ChildRow), 1);
			ExpectSameRow(TEXT("The child's field is under the second parent"), GetOwnerRow(FieldRowUnderB), ParentBRow);
			TestTrue(TEXT("The field under the second parent still reads as Internal."), IsReadInternal(FieldRowUnderB));
			TestEqual(TEXT("The first parent has no field for the child."), CountFieldsForValue(ParentARow, ChildRow), 0);
		});
		It("RemovingAnInheritedComponentKeepsItsField", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FInheritedFixture Fixture;
			if (!CreateInheritedFixture(Fixture))
			{
				return;
			}
			TestTrue(TEXT("The inherited component is removed."), UE::SceneGraphAPI::RemoveComponent(Fixture.Instance, Fixture.Component));
			ExpectKeptAbsentField(TEXT("Removing an inherited component"), Fixture.ComponentFieldRow, Fixture.InstanceRow);
		});

		It("UndoOfInheritedComponentRemovalRelinksTheSameField", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			if (!TestNotNull(TEXT("The editor is available for transactions."), GEditor))
			{
				return;
			}
			FInheritedFixture Fixture;
			if (!CreateInheritedFixture(Fixture))
			{
				return;
			}
			bUsedTransactions = true;
			{
				const FScopedTransaction Transaction(LOCTEXT("RemoveComponent", "Remove Component"));
				TestTrue(TEXT("The inherited component is destroyed the way the editor removes it."),
					UE::SceneGraphAPI::DestroyComponent(Fixture.Instance, Fixture.Component));
			}
			ExpectKeptAbsentField(TEXT("Removing an inherited component"), Fixture.ComponentFieldRow, Fixture.InstanceRow);

			{
				FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
				TestTrue(TEXT("The removal is undone."), GEditor->UndoTransaction());
			}
			if (!TestTrue(TEXT("Undo brings the component back on the instance."), IsValid(Fixture.Component) && Fixture.Component->GetEntity() == Fixture.Instance))
			{
				return;
			}
			const FTedsRowHandle InstanceRow = FindOrAddCompatibleRow(*Fixture.Instance);
			const FTedsRowHandle ComponentRow = FindOrAddCompatibleRow(*Fixture.Component);
			const FTedsRowHandle Resolved = ResolveComponentField(InstanceRow, ComponentRow, *Fixture.Component);
			ExpectSameRow(TEXT("The restored component relinks the same field"), Resolved, Fixture.ComponentFieldRow);
			ExpectLinked(TEXT("The relinked field"), Fixture.ComponentFieldRow, InstanceRow, ComponentRow);
			TestFalse(TEXT("Every field is linked again, so the tag is cleared."), IsTagged(InstanceRow));
		});

		It("RemovingAnInheritedOwnedEntityKeepsItsField", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			FInheritedFixture Fixture;
			if (!CreateInheritedFixture(Fixture))
			{
				return;
			}
			TestTrue(TEXT("The inherited owned entity is removed."), UE::SceneGraphAPI::RemoveOwnedEntity(Fixture.Instance, Fixture.OwnedEntity));
			ExpectKeptAbsentField(TEXT("Removing an inherited owned entity"), Fixture.OwnedEntityFieldRow, Fixture.InstanceRow);
		});

		It("UndoOfInheritedOwnedEntityRemovalRelinksTheSameField", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			if (!TestNotNull(TEXT("The editor is available for transactions."), GEditor))
			{
				return;
			}
			FInheritedFixture Fixture;
			if (!CreateInheritedFixture(Fixture))
			{
				return;
			}
			bUsedTransactions = true;
			{
				const FScopedTransaction Transaction(LOCTEXT("RemoveEntity", "Remove Entity"));
				Fixture.Instance->Modify();
				Fixture.OwnedEntity->Modify();
				TestTrue(TEXT("The inherited owned entity is removed."), UE::SceneGraphAPI::RemoveOwnedEntity(Fixture.Instance, Fixture.OwnedEntity));
			}
			ExpectKeptAbsentField(TEXT("Removing an inherited owned entity"), Fixture.OwnedEntityFieldRow, Fixture.InstanceRow);

			{
				FObjectCompatibilityImmediateScope ImmediateScope(*Compatibility);
				TestTrue(TEXT("The removal is undone."), GEditor->UndoTransaction());
			}
			if (!TestTrue(TEXT("Undo puts the owned entity back under the instance."), Fixture.OwnedEntity->GetParentNative() == Fixture.Instance))
			{
				return;
			}
			const FTedsRowHandle InstanceRow = FindOrAddCompatibleRow(*Fixture.Instance);
			const FTedsRowHandle OwnedEntityRow = FindOrAddCompatibleRow(*Fixture.OwnedEntity);
			const FTedsRowHandle Resolved = ResolveField(InstanceRow, OwnedEntityRow, Fixture.OwnedEntity->GetFName());
			ExpectSameRow(TEXT("The restored entity relinks the same field"), Resolved, Fixture.OwnedEntityFieldRow);
			ExpectLinked(TEXT("The relinked field"), Fixture.OwnedEntityFieldRow, InstanceRow, OwnedEntityRow);
			TestFalse(TEXT("Every field is linked again, so the tag is cleared."), IsTagged(InstanceRow));
		});

		It("ReplacingADeclaredComponentProbe", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			if (!TestNotNull(TEXT("The editor is available for transactions."), GEditor))
			{
				return;
			}
			verse::entity* Parent = nullptr;
			verse::entity* Child = nullptr;
			FTedsRowHandle ParentRow;
			FTedsRowHandle ChildRow;
			if (!CreateEntityPair(Parent, Child, ParentRow, ChildRow))
			{
				return;
			}
			verse::transform_component* Component = CreateComponentWithRow(*Parent);
			if (!TestNotNull(TEXT("A component was added to the owner."), Component))
			{
				return;
			}
			ExpectDeclaredHere(*Component);
			const FTedsRowHandle FieldRow = ResolveComponentField(ParentRow, FindOrAddCompatibleRow(*Component), *Component);
			if (FieldRow == FTedsRowHandle{})
			{
				return;
			}
			AuthorReadInternal(Component, FieldRow);
			ProbeReplace(TEXT("Declared"), *Parent, ParentRow, *Component, FieldRow);
		});

		It("ReplacingAnInheritedComponentProbe", [this]()
		{
			if (!RequireReady())
			{
				return;
			}
			if (!TestNotNull(TEXT("The editor is available for transactions."), GEditor))
			{
				return;
			}
			FInheritedFixture Fixture;
			if (!CreateInheritedFixture(Fixture))
			{
				return;
			}
			ProbeReplace(TEXT("Inherited"), *Fixture.Instance, Fixture.InstanceRow, *Fixture.Component, Fixture.ComponentFieldRow);
		});
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_WORKER
