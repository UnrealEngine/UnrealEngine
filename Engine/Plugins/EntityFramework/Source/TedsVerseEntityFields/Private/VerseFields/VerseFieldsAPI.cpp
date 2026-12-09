// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseFields/VerseFieldsAPI.h"

#include "VerseFieldsFactory.h"
#include "Containers/Array.h"
#include "Containers/ChunkedArray.h"
#include "Containers/Map.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/MemStack.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"
#include "UObject/OverridableManager.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/Package.h"
#include "VerseFields/VerseFieldsColumns.h"
#include "VerseFields/VerseFieldsInternal.h"
#include "VerseFields/VerseFieldsRelations.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

UE_DEFINE_ERROR_MODULE(UE::EntityEditor::VerseFields);
UE_DEFINE_ERROR(UE::EntityEditor::VerseFields, NotAFieldRow);
UE_DEFINE_ERROR(UE::EntityEditor::VerseFields, FieldNotDeclaredHere);
UE_DEFINE_ERROR(UE::EntityEditor::VerseFields, NoValueName);
UE_DEFINE_ERROR(UE::EntityEditor::VerseFields, FieldNotVar);

DEFINE_LOG_CATEGORY_STATIC(LogVerseFieldsAPI, Log, All);

namespace UE::EntityEditor::VerseFields::Private
{
	using namespace UE::Editor::DataStorage;

	struct FPendingSwap
	{
		RowHandle OldRow;
		const UObject* OldObj;
		UObject*  NewObj;
	};

	TOptional<EVerseAccessLevel> FindAuthoredFieldAccess(const ICoreProvider& Storage, RowHandle FieldRow, EVerseFieldAccessVerb Verb)
	{
		switch (Verb)
		{
		case EVerseFieldAccessVerb::Read:
			if (const FVerseReadAccessColumn* Column = Storage.GetColumn<FVerseReadAccessColumn>(FieldRow))
			{
				return Column->ReadAccess;
			}
			break;

		case EVerseFieldAccessVerb::Write:
			if (const FVerseWriteAccessColumn* Column = Storage.GetColumn<FVerseWriteAccessColumn>(FieldRow))
			{
				return Column->WriteAccess;
			}
			break;

		case EVerseFieldAccessVerb::Construct:
			if (const FVerseConstructorAccessColumn* Column = Storage.GetColumn<FVerseConstructorAccessColumn>(FieldRow))
			{
				return Column->ConstructorAccess;
			}
			break;
		}
		return TOptional<EVerseAccessLevel>{};
	}

	void WriteAuthoredFieldAccess(ICoreProvider& Storage, RowHandle FieldRow, EVerseFieldAccessVerb Verb, const TOptional<EVerseAccessLevel>& Access)
	{
		switch (Verb)
		{
		case EVerseFieldAccessVerb::Read:
			if (Access.IsSet())
			{
				Storage.AddColumn(FieldRow, FVerseReadAccessColumn{ .ReadAccess = Access.GetValue() });
			}
			else
			{
				Storage.RemoveColumns<FVerseReadAccessColumn>(FieldRow);
			}
			break;

		case EVerseFieldAccessVerb::Write:
			if (Access.IsSet())
			{
				Storage.AddColumn(FieldRow, FVerseWriteAccessColumn{ .WriteAccess = Access.GetValue() });
			}
			else
			{
				Storage.RemoveColumns<FVerseWriteAccessColumn>(FieldRow);
			}
			break;

		case EVerseFieldAccessVerb::Construct:
			if (Access.IsSet())
			{
				Storage.AddColumn(FieldRow, FVerseConstructorAccessColumn{ .ConstructorAccess = Access.GetValue() });
			}
			else
			{
				Storage.RemoveColumns<FVerseConstructorAccessColumn>(FieldRow);
			}
			break;
		}

		// Undo and redo restores also come through here, so they refresh like SetFieldAccess
		Storage.ActivateQueries(FieldAccessChangedActivationName);
	}

	RowHandle TryAdoptExistingField(ICoreProvider& Storage, RowHandle ParentRow, FName MementoFName)
	{
		const UVerseEntityFieldsFactory* Factory = Storage.FindFactory<UVerseEntityFieldsFactory>();
		if (!ensureMsgf(Factory, TEXT("Missing VerseEntityFieldsFactory")))
		{
			return InvalidRowHandle;
		}
		const RelationTypeHandle VerseFieldOfHandle = Factory->VerseFieldOfRelationHandle;
		if (VerseFieldOfHandle == InvalidRelationTypeHandle)
		{
			return InvalidRowHandle;
		}

		RowHandle Oldest = InvalidRowHandle;
		int32 MatchCount = 0;

		Storage.ForEachRelationSubject(VerseFieldOfHandle, ParentRow,
			[&Storage, &MementoFName, &Oldest, &MatchCount](RowHandle FieldRow)
			{
				const FObjectValueNameColumn* Memento = Storage.GetColumn<FObjectValueNameColumn>(FieldRow);
				if (!Memento || Memento->ObjectValueName != MementoFName)
				{
					return;
				}

				MatchCount++;
				if (Oldest == InvalidRowHandle || FieldRow < Oldest)
				{
					Oldest = FieldRow;
				}
			});

		if (MatchCount > 1)
		{
			UE_LOGF(LogTemp, Warning,
				"[VerseFields] Found %d candidate Field rows for parent row %llu memento '%ls'; adopting oldest (%llu).",
				MatchCount, ParentRow.AsNumber(), *MementoFName.ToString(), Oldest.AsNumber());
		}
		return Oldest;
	}

	FTedsRowHandle FindLinkedFieldRow(
		const ICoreProvider& Storage,
		RelationTypeHandle VerseFieldOfHandle,
		RelationTypeHandle VerseFieldValueOfHandle,
		FTedsRowHandle ParentRow,
		FTedsRowHandle ChildRow)
	{
		FTedsRowHandle Oldest{};
		Storage.ForEachRelationObject(VerseFieldValueOfHandle, ChildRow,
			[&Storage, &Oldest, VerseFieldOfHandle, ParentRow](RowHandle FieldRow)
			{
				if (Oldest != FTedsRowHandle{} && Oldest < FieldRow)
				{
					return;
				}

				bool bOwnedByParent = false;
				Storage.ForEachRelationObject(VerseFieldOfHandle, FieldRow,
					[&bOwnedByParent, ParentRow](RowHandle OwnerRow)
					{
						bOwnedByParent = bOwnedByParent || OwnerRow == ParentRow;
					});
				if (bOwnedByParent)
				{
					Oldest = FieldRow;
				}
			});
		return Oldest;
	}

	/** Removes FVerseFieldMayHaveOrphansTag from ParentRow once every field it owns has a value link again. */
	void ClearOrphansTagIfAllFieldsLinked(
		ICoreProvider& Storage,
		RelationTypeHandle VerseFieldOfHandle,
		RelationTypeHandle VerseFieldValueOfHandle,
		FTedsRowHandle ParentRow)
	{
		bool bHasUnlinkedField = false;
		Storage.ForEachRelationSubject(VerseFieldOfHandle, ParentRow,
			[&Storage, &bHasUnlinkedField, VerseFieldValueOfHandle](RowHandle FieldRow)
			{
				if (bHasUnlinkedField)
				{
					return;
				}

				bool bHasValue = false;
				Storage.ForEachRelationSubject(VerseFieldValueOfHandle, FieldRow,
					[&Storage, &bHasValue](RowHandle SubjectRow)
					{
						// Relation cleanup can lag row removal; a dead value row is not a link.
						if (Storage.IsRowAssigned(SubjectRow))
						{
							bHasValue = true;
						}
					});
				bHasUnlinkedField = !bHasValue;
			});
		if (!bHasUnlinkedField)
		{
			Storage.RemoveColumns<FVerseFieldMayHaveOrphansTag>(ParentRow);
		}
	}

	/**
	 * Destroys every Field row ValueRow is the value of, except KeepFieldRow. A value has exactly one parent, so it is the value
	 * of exactly one field and any other is stale. Undo and redo of a reparent restore the hierarchy without RemoveOwnedEntity,
	 * which leaves the field under the other parent still linked to the value.
	 */
	void RemoveOtherFieldsForValue(
		ICoreProvider& Storage,
		RelationTypeHandle VerseFieldValueOfHandle,
		FTedsRowHandle ValueRow,
		FTedsRowHandle KeepFieldRow)
	{
		// Collect first so the relation isn't mutated while it is being iterated.
		TArray<FTedsRowHandle, TInlineAllocator<4>> StaleFieldRows;
		Storage.ForEachRelationObject(VerseFieldValueOfHandle, ValueRow,
			[&Storage, &StaleFieldRows, KeepFieldRow](FTedsRowHandle FieldRow)
			{
				// VerseFieldValueOf also links module instances to their Verse path rows; leave those alone.
				if (FieldRow != KeepFieldRow && IsFieldRow(Storage, FieldRow))
				{
					StaleFieldRows.Add(FieldRow);
				}
			});
		for (const FTedsRowHandle FieldRow : StaleFieldRows)
		{
			DestroyFieldRowAndItsRelations(Storage, FieldRow);
		}
	}

	/** RemoveFieldValue with the declared-here decision already made, for callers that may no longer reach the value object. */
	ERemovedFieldValue RemoveFieldValue(ICoreProvider& Storage, FTedsRowHandle ValueRow, bool bDeclaredHere)
	{
		if (!IsEnabled() || !Storage.IsRowAssigned(ValueRow))
		{
			return ERemovedFieldValue::NoField;
		}

		const UVerseEntityFieldsFactory* Factory = Storage.FindFactory<UVerseEntityFieldsFactory>();
		if (!ensureMsgf(Factory, TEXT("Missing VerseEntityFieldsFactory")))
		{
			return ERemovedFieldValue::NoField;
		}
		const RelationTypeHandle VerseFieldValueOfHandle = Factory->VerseFieldValueOfRelationHandle;
		if (VerseFieldValueOfHandle == InvalidRelationTypeHandle)
		{
			return ERemovedFieldValue::NoField;
		}

		// Collect first so the relation isn't mutated while it is being iterated.
		FMemMark Mark(FMemStack::Get());
		TArray<FTedsRowHandle, TMemStackAllocator<>> FieldRows;
		Storage.ForEachRelationObject(VerseFieldValueOfHandle, ValueRow,
			[&Storage, &FieldRows](FTedsRowHandle FieldRow)
			{
				// Non-field rows (module instance links to Verse path rows) are not ours to remove.
				if (IsFieldRow(Storage, FieldRow))
				{
					FieldRows.Add(FieldRow);
				}
			});
		if (FieldRows.IsEmpty())
		{
			return ERemovedFieldValue::NoField;
		}

		if (bDeclaredHere)
		{
			for (const FTedsRowHandle FieldRow : FieldRows)
			{
				DestroyFieldRowAndItsRelations(Storage, FieldRow);
			}
			return ERemovedFieldValue::FieldDestroyed;
		}

		for (const FTedsRowHandle FieldRow : FieldRows)
		{
			Storage.DestroyRelation(VerseFieldValueOfHandle, ValueRow, FieldRow);
		}
		MarkFieldRowOwnersMayHaveOrphans(Storage, Factory->VerseFieldOfRelationHandle, FieldRows);
		return ERemovedFieldValue::FieldKept;
	}

	RowHandle FindOrCreateFieldRowInternal(
		ICoreProvider& Storage,
		RowHandle ParentRow,
		RowHandle ChildRow,
		FName ChildFName,
		const UScriptStruct* RoleTag)
	{
		if (!IsEnabled() || !Storage.IsRowAssigned(ParentRow) || !Storage.IsRowAssigned(ChildRow))
		{
			return InvalidRowHandle;
		}

		const UVerseEntityFieldsFactory* Factory = Storage.FindFactory<UVerseEntityFieldsFactory>();
		if (Factory == nullptr)
		{
			return InvalidRowHandle;
		}
		const RelationTypeHandle VerseFieldOfHandle = Factory->VerseFieldOfRelationHandle;
		const RelationTypeHandle VerseFieldValueOfHandle = Factory->VerseFieldValueOfRelationHandle;
		const TableHandle FieldTable = Storage.FindTable(FieldTableName);
		if (FieldTable == InvalidTableHandle || VerseFieldOfHandle == InvalidRelationTypeHandle || VerseFieldValueOfHandle == InvalidRelationTypeHandle)
		{
			return InvalidRowHandle;
		}
		
		// Situations
		// ===========
		// 1. Reinstancing is explicitly rewiring a field row that existed on the old entity and pointed to an old value (entity or component)
		//    The field is put into "pending" and this path claims a pending row after the entity is rebooted.  Both the VerseFieldOf and
		//    VerseFieldValueOf relationships need to be established.
		
		// 2. Reinstancing an object that is a value of another field.  The other field still exists because the parent object
		//    was not reinstanced (common case would be an entity pointing to a child prefab and we reinstance the child prefab).
		//    In this case, the value that the field is pointing to was severed (it was replaced) - but the field is still around
		//    We need to find the appropriate field for this row to be attached to.  This relies upon the unique name of the object
		//    that was replaced.
		
		// 3. The happy path - we are creating a field for a new value for the first time.

		// Order: claim a pending row (1), reuse the field ChildRow is already linked to under ParentRow, run the
		// name scan (2) only when ParentRow has FVerseFieldMayHaveOrphansTag, then create (3).

		// Situation 1
		const RowHandle PendingFieldRow = ClaimPendingFieldRow(Storage, ChildRow);
		if (PendingFieldRow != InvalidRowHandle)
		{
			// The parent-side transfer in OnObjectsReinstancedForVerseRows may have already
			// wired VerseFieldOf(PendingFieldRow, ParentRow) via the happy path if the parent
			// entity's new row was assigned at reinstancing time. Guard against the duplicate.
			bool bParentAlreadyWired = false;
			Storage.ForEachRelationObject(VerseFieldOfHandle, PendingFieldRow,
				[&bParentAlreadyWired, ParentRow](RowHandle ObjectRow)
				{
					if (ObjectRow == ParentRow)
					{
						bParentAlreadyWired = true;
					}
				});
			if (!bParentAlreadyWired)
			{
				Storage.CreateRelation(VerseFieldOfHandle, PendingFieldRow, ParentRow);
			}
			
			bool bValueAlreadyWired = false;
			Storage.ForEachRelationObject(VerseFieldValueOfHandle, ChildRow,
				[&bValueAlreadyWired, PendingFieldRow](RowHandle ObjectRow)
				{
					if (ObjectRow == PendingFieldRow)
					{
						bValueAlreadyWired = true;
					}
				});
			if (!bValueAlreadyWired)
			{
				Storage.CreateRelation(VerseFieldValueOfHandle, ChildRow, PendingFieldRow);
			}

			RemoveOtherFieldsForValue(Storage, VerseFieldValueOfHandle, ChildRow, PendingFieldRow);
			return PendingFieldRow;
		}

		if (const FTedsRowHandle LinkedFieldRow = FindLinkedFieldRow(Storage, VerseFieldOfHandle, VerseFieldValueOfHandle, ParentRow, ChildRow);
			LinkedFieldRow != FTedsRowHandle{})
		{
			RemoveOtherFieldsForValue(Storage, VerseFieldValueOfHandle, ChildRow, LinkedFieldRow);
			return LinkedFieldRow;
		}

		// Situation 2
		const bool bMayHaveOrphans = Storage.HasColumns<FVerseFieldMayHaveOrphansTag>(ParentRow);
		if (const RowHandle ExistingFieldRow = bMayHaveOrphans ? TryAdoptExistingField(Storage, ParentRow, ChildFName) : InvalidRowHandle;
			ExistingFieldRow != InvalidRowHandle)
		{
			// A field adopted while parked would be destroyed by the stale-pending processor.
			ReleasePendingFieldRow(Storage, ExistingFieldRow);

			TArray<RowHandle> PriorSubjects;
			Storage.ForEachRelationSubject(VerseFieldValueOfHandle, ExistingFieldRow,
				[&PriorSubjects, ChildRow](RowHandle SubjectRow)
				{
					if (SubjectRow != ChildRow)
					{
						PriorSubjects.Add(SubjectRow);
					}
				});
			for (const RowHandle PriorSubject : PriorSubjects)
			{
				Storage.DestroyRelation(VerseFieldValueOfHandle, PriorSubject, ExistingFieldRow);
			}

			bool bAlreadyWired = false;
			Storage.ForEachRelationObject(VerseFieldValueOfHandle, ChildRow,
				[&bAlreadyWired, ExistingFieldRow](RowHandle ObjectRow)
				{
					if (ObjectRow == ExistingFieldRow)
					{
						bAlreadyWired = true;
					}
				});
			if (!bAlreadyWired)
			{
				Storage.CreateRelation(VerseFieldValueOfHandle, ChildRow, ExistingFieldRow);
			}

			RemoveOtherFieldsForValue(Storage, VerseFieldValueOfHandle, ChildRow, ExistingFieldRow);
			ClearOrphansTagIfAllFieldsLinked(Storage, VerseFieldOfHandle, VerseFieldValueOfHandle, ParentRow);
			return ExistingFieldRow;
		}
		if (bMayHaveOrphans)
		{
			ClearOrphansTagIfAllFieldsLinked(Storage, VerseFieldOfHandle, VerseFieldValueOfHandle, ParentRow);
		}

		// Situation 3
		const RowHandle FieldRow = Storage.AddRow(FieldTable);

		Storage.AddColumn(FieldRow, RoleTag);
		Storage.AddColumn(FieldRow, FObjectValueNameColumn{ .ObjectValueName = ChildFName });

		// An access specifier belongs to a Verse field's declaration, and only the object that added the
		// entity/component declares it. Field rows exist per subobject, including inherited ones, so the
		// column is seeded only when the value is a UBaseVerseSubobject with its specifier set AND the
		// subobject was added here.
		//
		// Presence therefore implies the declaration site, but absence means only "nothing authored here"
		// - a declaring row whose specifier was never set also has no column. IsFieldDeclaredHere
		// distinguishes that Public default from an inherited field that needs archetype resolution.
		//
		// Only read access is seeded; write and constructor have no serialized source yet:
		//
		//    var<write_access_specifier> ?SomeField<access_specifier>
		//
		// Note: This is a workaround for serialization of access specifiers for entity + component fields.  The access specifier data is stored on
		// the value of the field, where as the field itself doesn't have specific representation in UObject serialization.  Expect some churn here.
		if (const FTypedElementUObjectColumn* ObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(ChildRow))
		{
			if (const UBaseVerseSubobject* Subobject = Cast<UBaseVerseSubobject>(ObjectColumn->Object.Get()))
			{
				const TOptional<EVerseAccessLevel> Authored =
					UE::AccessSpecifier::GetOwningFieldAccessSpecifier(Subobject).GetAccess();
				if (Authored.IsSet() && IsFieldDeclaredHere(*Subobject))
				{
					Storage.AddColumn(FieldRow, FVerseReadAccessColumn{ .ReadAccess = Authored.GetValue() });
				}
			}
		}

		Storage.CreateRelation(VerseFieldOfHandle, FieldRow, ParentRow);
		Storage.CreateRelation(VerseFieldValueOfHandle, ChildRow, FieldRow);

		RemoveOtherFieldsForValue(Storage, VerseFieldValueOfHandle, ChildRow, FieldRow);
		return FieldRow;
	}
}

namespace UE::EntityEditor::VerseFields
{
	using namespace UE::Editor::DataStorage;

	RowHandle FindOrCreateEntityFieldRow(
		ICoreProvider& Storage, RowHandle ParentRow, RowHandle EntityRow, UClass* Class, FName EntityFName)
	{
		return Private::FindOrCreateFieldRowInternal(
			Storage, ParentRow, EntityRow, EntityFName, FTedsEntityFieldTag::StaticStruct());
	}

	RowHandle FindOrCreateComponentFieldRow(
		ICoreProvider& Storage, RowHandle ParentRow, RowHandle ComponentRow, UClass* KeyClass, FName ComponentFName)
	{
		return Private::FindOrCreateFieldRowInternal(
			Storage, ParentRow, ComponentRow, ComponentFName, FTedsComponentFieldTag::StaticStruct());
	}

	RowHandle FindOrCreateEntityFieldRow(
		IQueryContext& Context,
		RowHandle ParentRow, RowHandle EntityRow,
		UClass* Class, FName EntityFName)
	{
		if (!IsEnabled())
		{
			return InvalidRowHandle;
		}

		struct FFindOrCreateEntityFieldCmd
		{
			void operator()()
			{
				ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
				if (!Storage)
				{
					return;
				}
				(void)FindOrCreateEntityFieldRow(*Storage, ParentRow, EntityRow, Class, EntityFName);
			}
			RowHandle ParentRow;
			RowHandle EntityRow;
			UClass* Class;
			FName EntityFName;
		};

		Context.PushCommand(FFindOrCreateEntityFieldCmd{
			.ParentRow = ParentRow,
			.EntityRow = EntityRow,
			.Class = Class,
			.EntityFName = EntityFName });

		return InvalidRowHandle;
	}

	RowHandle FindOrCreateComponentFieldRow(
		IQueryContext& Context,
		RowHandle ParentRow, RowHandle ComponentRow,
		UClass* KeyClass, FName ComponentFName)
	{
		if (!IsEnabled())
		{
			return InvalidRowHandle;
		}

		struct FFindOrCreateComponentFieldCmd
		{
			void operator()()
			{
				ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
				if (!Storage)
				{
					return;
				}
				(void)FindOrCreateComponentFieldRow(*Storage, ParentRow, ComponentRow, KeyClass, ComponentFName);
			}
			RowHandle ParentRow;
			RowHandle ComponentRow;
			UClass* KeyClass;
			FName ComponentFName;
		};

		Context.PushCommand(FFindOrCreateComponentFieldCmd{
			.ParentRow = ParentRow,
			.ComponentRow = ComponentRow,
			.KeyClass = KeyClass,
			.ComponentFName = ComponentFName });

		return InvalidRowHandle;
	}

	RowHandle FindFieldRowForValue(const ICoreProvider& Storage, RowHandle ValueRow)
	{
		if (!IsEnabled() || !Storage.IsRowAssigned(ValueRow))
		{
			return InvalidRowHandle;
		}
		const RelationTypeHandle VerseFieldValueOfHandle = Storage.FindRelationType(VerseFieldValueOfRelationName);
		if (VerseFieldValueOfHandle == InvalidRelationTypeHandle)
		{
			return InvalidRowHandle;
		}

		RowHandle FieldRow = InvalidRowHandle;
		Storage.ForEachRelationObject(VerseFieldValueOfHandle, ValueRow,
			[&FieldRow](RowHandle ObjectRow)
			{
				if (FieldRow == InvalidRowHandle)
				{
					FieldRow = ObjectRow;
				}
			});
		return FieldRow;
	}

	bool IsFieldDeclaredHere(const UObject& ValueObject)
	{
		// Cooked packages are saved without overridable serialization data. Use the archetype here instead
		const UPackage* Package = ValueObject.GetPackage();
		if (Package && Package->bIsCookedForEditor)
		{
			const UObject* Archetype = ValueObject.GetArchetype();
			return Archetype == nullptr || Archetype->HasAnyFlags(RF_ClassDefaultObject);
		}

		if (const FOverriddenPropertySet* Overrides = FOverridableManager::Get().GetOverriddenProperties(&ValueObject))
		{
			return Overrides->WasAdded();
		}
		return true;
	}

	bool IsFieldDeclaredHere(ICoreProvider& Storage, RowHandle FieldRow)
	{
		if (!IsEnabled() || !Storage.IsRowAssigned(FieldRow))
		{
			return false;
		}
		const RelationTypeHandle VerseFieldValueOfHandle = Storage.FindRelationType(VerseFieldValueOfRelationName);
		if (VerseFieldValueOfHandle == InvalidRelationTypeHandle)
		{
			return false;
		}

		// VerseFieldValueOf direction: Value = Subject, Field = Object.
		const RowHandle ValueRow = Storage.GetRelationSubject(VerseFieldValueOfHandle, FieldRow);
		if (!Storage.IsRowAssigned(ValueRow))
		{
			return false;
		}
		const FTypedElementUObjectColumn* ObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(ValueRow);
		const UObject* ValueObject = ObjectColumn != nullptr ? ObjectColumn->Object.Get() : nullptr;
		return ValueObject != nullptr && IsFieldDeclaredHere(*ValueObject);
	}

	bool IsFieldRow(const ICoreProvider& Storage, RowHandle Row)
	{
		return Storage.IsRowAssigned(Row)
			&& (Storage.HasColumns<FTedsEntityFieldTag>(Row) || Storage.HasColumns<FTedsComponentFieldTag>(Row));
	}

	bool IsFieldVar(const ICoreProvider& Storage, RowHandle FieldRow)
	{
		return Storage.HasColumns<FVerseIsVarTag>(FieldRow);
	}

	bool IsFieldFinal(const ICoreProvider& Storage, RowHandle FieldRow)
	{
		return Storage.HasColumns<FVerseIsFinalTag>(FieldRow);
	}

	TValueOrError<void, UE::UnifiedError::FError> SetFieldVar(ICoreProvider& Storage, RowHandle FieldRow, bool bIsVar)
	{
		if (!IsFieldRow(Storage, FieldRow))
		{
			return MakeError(NotAFieldRow(FieldRow.AsNumber()));
		}

		if (bIsVar)
		{
			Storage.AddColumn<FVerseIsVarTag>(FieldRow);
		}
		else
		{
			Storage.RemoveColumns<FVerseIsVarTag>(FieldRow);
		}
		return MakeValue();
	}

	TValueOrError<void, UE::UnifiedError::FError> SetFieldFinal(ICoreProvider& Storage, RowHandle FieldRow, bool bIsFinal)
	{
		if (!IsFieldRow(Storage, FieldRow))
		{
			return MakeError(NotAFieldRow(FieldRow.AsNumber()));
		}

		if (bIsFinal)
		{
			Storage.AddColumn<FVerseIsFinalTag>(FieldRow);
		}
		else
		{
			Storage.RemoveColumns<FVerseIsFinalTag>(FieldRow);
		}
		return MakeValue();
	}

	TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> GetFieldAccess(const ICoreProvider& Storage, RowHandle FieldRow, EVerseFieldAccessVerb Verb)
	{
		if (!IsFieldRow(Storage, FieldRow))
		{
			return MakeError(NotAFieldRow(FieldRow.AsNumber()));
		}

		// Checked first so a let-bound field costs no archetype walk.
		if (Verb == EVerseFieldAccessVerb::Write && !IsFieldVar(Storage, FieldRow))
		{
			return MakeError(FieldNotVar(FieldRow.AsNumber()));
		}

		return MakeValue(FindFieldDeclaration(Storage, FieldRow, Verb).AuthoredAccess.Get(EVerseAccessLevel::Public));
	}

	TValueOrError<void, UE::UnifiedError::FError> SetFieldAccess(
		ICoreProvider& Storage, RowHandle FieldRow, EVerseFieldAccessVerb Verb, EVerseAccessLevel NewAccess)
	{
		if (!IsFieldRow(Storage, FieldRow))
		{
			return MakeError(NotAFieldRow(FieldRow.AsNumber()));
		}

		if (Verb == EVerseFieldAccessVerb::Write && !IsFieldVar(Storage, FieldRow))
		{
			return MakeError(FieldNotVar(FieldRow.AsNumber()));
		}

		if (!IsFieldDeclaredHere(Storage, FieldRow))
		{
			return MakeError(FieldNotDeclaredHere(FieldRow.AsNumber()));
		}

		Private::WriteAuthoredFieldAccess(Storage, FieldRow, Verb, NewAccess);
		return MakeValue();
	}

	TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> GetFieldOwnerRow(const ICoreProvider& Storage, RowHandle FieldRow)
	{
		if (!IsFieldRow(Storage, FieldRow))
		{
			return MakeError(NotAFieldRow(FieldRow.AsNumber()));
		}

		const RelationTypeHandle VerseFieldOfHandle = Storage.FindRelationType(VerseFieldOfRelationName);
		if (VerseFieldOfHandle == InvalidRelationTypeHandle)
		{
			return MakeValue(FTedsRowHandle{});
		}

		const RowHandle OwnerRow = Storage.GetRelationObject(VerseFieldOfHandle, FieldRow);
		return MakeValue(Storage.IsRowAssigned(OwnerRow) ? OwnerRow : InvalidRowHandle);
	}

	TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> GetFieldValueRow(const ICoreProvider& Storage, RowHandle FieldRow)
	{
		if (!IsFieldRow(Storage, FieldRow))
		{
			return MakeError(NotAFieldRow(FieldRow.AsNumber()));
		}

		const RelationTypeHandle VerseFieldValueOfHandle = Storage.FindRelationType(VerseFieldValueOfRelationName);
		if (VerseFieldValueOfHandle == InvalidRelationTypeHandle)
		{
			return MakeValue(FTedsRowHandle{});
		}

		const RowHandle ValueRow = Storage.GetRelationSubject(VerseFieldValueOfHandle, FieldRow);
		return MakeValue(Storage.IsRowAssigned(ValueRow) ? ValueRow : InvalidRowHandle);
	}

	TValueOrError<FName, UE::UnifiedError::FError> SetFieldValueName(ICoreProvider& Storage, RowHandle FieldRow, FName NewName)
	{
		if (!IsFieldRow(Storage, FieldRow))
		{
			return MakeError(NotAFieldRow(FieldRow.AsNumber()));
		}

		FObjectValueNameColumn* ValueNameColumn = Storage.GetColumn<FObjectValueNameColumn>(FieldRow);
		if (ValueNameColumn == nullptr)
		{
			return MakeError(NoValueName(FieldRow.AsNumber()));
		}

		const FName PreviousName = ValueNameColumn->ObjectValueName;
		ValueNameColumn->ObjectValueName = NewName;
		return MakeValue(PreviousName);
	}

	int32 RemoveFieldRowsOwnedBy(ICoreProvider& Storage, RowHandle OwnerRow)
	{
		if (!Storage.IsRowAssigned(OwnerRow))
		{
			return 0;
		}

		const RelationTypeHandle VerseFieldOfHandle = Storage.FindRelationType(VerseFieldOfRelationName);
		if (VerseFieldOfHandle == InvalidRelationTypeHandle)
		{
			return 0;
		}

		// Collect first so the relation isn't mutated while it is being iterated.
		TArray<RowHandle, TInlineAllocator<8>> FieldRows;
		Storage.ForEachRelationSubject(VerseFieldOfHandle, OwnerRow,
			[&FieldRows](RowHandle FieldRow)
			{
				FieldRows.Add(FieldRow);
			});
		for (const RowHandle FieldRow : FieldRows)
		{
			Storage.RemoveRow(FieldRow);
		}
		return FieldRows.Num();
	}

	void OnObjectsReinstancedForVerseRows(const TMap<UObject*, UObject*>& OldToNewMap)
	{
		if (OldToNewMap.IsEmpty())
		{
			return;
		}

		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		ICompatibilityProvider* Compat = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
		if (!Storage || !Compat)
		{
			return;
		}

		FMemMark Mark(FMemStack::Get());

		TChunkedArray<Private::FPendingSwap, /*ChunkBytes=*/4096, TMemStackAllocator<>> Pending;
		for (const TPair<UObject*, UObject*>& Pair : OldToNewMap)
		{
			UObject* Old = Pair.Key;
			UObject* New = Pair.Value;
			if (!Old)
			{
				continue;
			}

			const RowHandle OldRow = Compat->FindRowWithCompatibleObject(Old);
			if (!Storage->IsRowAssigned(OldRow))
			{
				continue;
			}

			Pending.AddElement(Private::FPendingSwap{ OldRow, Old, New });
		}

		if (Pending.Num() == 0)
		{
			return;
		}

		const UVerseEntityFieldsFactory* Factory = Storage->FindFactory<UVerseEntityFieldsFactory>();
		if (!ensureMsgf(Factory, TEXT("Missing VerseEntityFieldsFactory")))
		{
			return;
		}
		const RelationTypeHandle VerseFieldOfHandle = Factory->VerseFieldOfRelationHandle;
		const RelationTypeHandle VerseFieldValueOfHandle = Factory->VerseFieldValueOfRelationHandle;

		for (int32 Index = 0; Index < Pending.Num(); ++Index)
		{
			const Private::FPendingSwap& Swap = Pending[Index];
			const RowHandle OldRow = Swap.OldRow;
			UObject* New = Swap.NewObj;

			if (!New)
			{
				// The map's old object stays valid here even when garbage; the row's weak pointer would read null.
				Private::RemoveFieldValue(*Storage, OldRow, Swap.OldObj != nullptr && IsFieldDeclaredHere(*Swap.OldObj));
				continue;
			}

			RowHandle NewRow = Compat->FindRowWithCompatibleObject(New);
			if (NewRow == InvalidRowHandle)
			{
				NewRow = Compat->AddCompatibleObject(New);
			}

			// Sever old relations and register pending entries so EntitySyncQuery processors can 
			// adopt the Field rows.

			if (VerseFieldValueOfHandle != InvalidRelationTypeHandle)
			{
				FMemMark InnerMark(FMemStack::Get());
				TArray<RowHandle, TMemStackAllocator<>> SelfFieldRows;
				Storage->ForEachRelationObject(VerseFieldValueOfHandle, OldRow,
					[Storage, &SelfFieldRows](RowHandle FieldRow)
					{
						// VerseFieldValueOf also links module instances to their Verse path rows; leave those alone.
						if (IsFieldRow(*Storage, FieldRow))
						{
							SelfFieldRows.Add(FieldRow);
						}
					});

				for (const RowHandle SelfFieldRow : SelfFieldRows)
				{
					AddPendingFieldRow(*Storage, SelfFieldRow, OldRow, NewRow);
				}
			}

			if (VerseFieldOfHandle != InvalidRelationTypeHandle)
			{
				FMemMark InnerMark(FMemStack::Get());
				TArray<RowHandle, TMemStackAllocator<>> ChildFieldRows;
				Storage->ForEachRelationSubject(VerseFieldOfHandle, OldRow,
					[&ChildFieldRows](RowHandle FieldRow)
					{
						ChildFieldRows.Add(FieldRow);
					});

				for (const RowHandle ChildFieldRow : ChildFieldRows)
				{
					Storage->DestroyRelation(VerseFieldOfHandle, ChildFieldRow, OldRow);

					RowHandle OldChildRow = InvalidRowHandle;
					if (VerseFieldValueOfHandle != InvalidRelationTypeHandle)
					{
						Storage->ForEachRelationSubject(VerseFieldValueOfHandle, ChildFieldRow,
							[&OldChildRow](RowHandle ValueRow)
							{
								OldChildRow = ValueRow;
							});
					}

					if (OldChildRow == InvalidRowHandle)
					{
						continue;
					}

					const FTypedElementUObjectColumn* ObjectColumn =
						Storage->GetColumn<FTypedElementUObjectColumn>(OldChildRow);
					if (!ObjectColumn)
					{
						continue;
					}

					UObject* OldChildObject = ObjectColumn->Object.Get();
					if (!OldChildObject)
					{
						continue;
					}

					UObject* const* NewChildObjectPtr = OldToNewMap.Find(OldChildObject);
					if (!NewChildObjectPtr || !(*NewChildObjectPtr))
					{
						continue;
					}

					RowHandle NewChildRow = Compat->FindRowWithCompatibleObject(*NewChildObjectPtr);
					if (NewChildRow == InvalidRowHandle)
					{
						NewChildRow = Compat->AddCompatibleObject(*NewChildObjectPtr);
					}

					// Skip the value-side sever by passing InvalidRowHandle as OldValueRow.
					// The VerseFieldValueOf relation (if any) connecting OldChildRow to ChildFieldRow
					// is handled when OldChildRow is processed as a value in its own loop iteration.
					AddPendingFieldRow(*Storage, ChildFieldRow, InvalidRowHandle, NewChildRow);
				}
			}
		}
	}

	ERemovedFieldValue RemoveFieldValue(ICoreProvider& Storage, FTedsRowHandle ValueRow, const UObject& ValueObject)
	{
		return Private::RemoveFieldValue(Storage, ValueRow, IsFieldDeclaredHere(ValueObject));
	}

	void MarkFieldOwnerMayHaveOrphans(ICoreProvider& Storage, FTedsRowHandle OwnerRow)
	{
		if (IsEnabled() && Storage.IsRowAssigned(OwnerRow))
		{
			Storage.AddColumn<FVerseFieldMayHaveOrphansTag>(OwnerRow);
		}
	}

	RelationTypeHandle FindFieldValueOfRelationType(const ICoreProvider& Storage)
	{
		return Storage.FindRelationType(VerseFieldValueOfRelationName);
	}

	FFieldDeclaration FindFieldDeclaration(const ICoreProvider& Storage, RowHandle FieldRow, EVerseFieldAccessVerb Verb)
	{
		const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> ValueRowResult = GetFieldValueRow(Storage, FieldRow);
		if (ValueRowResult.HasError())
		{
			return FFieldDeclaration{};
		}

		const RowHandle ValueRow = RowHandle(ValueRowResult.GetValue());
		const FTypedElementUObjectColumn* ObjectColumn = ValueRow != InvalidRowHandle
			? Storage.GetColumn<FTypedElementUObjectColumn>(ValueRow)
			: nullptr;
		const UObject* DeclaringObject = ObjectColumn != nullptr ? ObjectColumn->Object.Get() : nullptr;
		if (DeclaringObject == nullptr)
		{
			// Empty fields can still have an explicit policy.
			const TOptional<EVerseAccessLevel> Authored = Private::FindAuthoredFieldAccess(Storage, FieldRow, Verb);
			return Authored.IsSet()
				? FFieldDeclaration{ .Row = FieldRow, .AuthoredAccess = Authored }
				: FFieldDeclaration{};
		}

		// The first object up the archetype chain that declares the field is the only authority: its
		// registered row's column wins, an unregistered declaration supplies only its serialized Read
		// specifier, and nothing above the declaration is consulted.
		RowHandle DeclaringFieldRow = FieldRow;
		bool bDeclaredByArchetype = false;
		for (int32 Depth = 0; !IsFieldDeclaredHere(*DeclaringObject); ++Depth)
		{
			if (Depth == VerseFieldMaxArchetypeDepth)
			{
				UE_LOGF(LogVerseFieldsAPI, Warning,
					"FindFieldDeclaration: archetype chain from Field row %" UINT64_FMT " exceeded %d links; treating the field as undeclared.",
					FieldRow.AsNumber(), VerseFieldMaxArchetypeDepth);
				return FFieldDeclaration{};
			}

			const UObject* Archetype = DeclaringObject->GetArchetype();
			if (Archetype == nullptr || Archetype == DeclaringObject)
			{
				return FFieldDeclaration{};
			}
			DeclaringObject = Archetype;
			bDeclaredByArchetype = true;
		}

		// Only the declaring archetype's field row matters, so look it up once, after the walk above
		if (bDeclaredByArchetype)
		{
			const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
			if (Compatibility == nullptr)
			{
				return FFieldDeclaration{};
			}
			const RowHandle ArchetypeValueRow = Compatibility->FindRowWithCompatibleObject(DeclaringObject);
			DeclaringFieldRow = ArchetypeValueRow != InvalidRowHandle
				? FindFieldRowForValue(Storage, ArchetypeValueRow)
				: InvalidRowHandle;
		}

		if (DeclaringFieldRow != InvalidRowHandle)
		{
			return FFieldDeclaration{
				.Row = DeclaringFieldRow,
				.AuthoredAccess = Private::FindAuthoredFieldAccess(Storage, DeclaringFieldRow, Verb) };
		}
		if (Verb != EVerseFieldAccessVerb::Read)
		{
			return FFieldDeclaration{};
		}

		FFieldDeclaration Declaration{ .Object = DeclaringObject };
		if (const UBaseVerseSubobject* Subobject = Cast<UBaseVerseSubobject>(DeclaringObject))
		{
			Declaration.AuthoredAccess = UE::AccessSpecifier::GetOwningFieldAccessSpecifier(Subobject).GetAccess();
		}
		return Declaration;
	}

#if WITH_AUTOMATION_WORKER
	namespace Private
	{
		RowHandle AddFieldRowForTesting(
			ICoreProvider& Storage, const UScriptStruct* KindTag, RowHandle OwnerRow, RowHandle ValueRow, FName ValueName)
		{
			const TableHandle FieldTable = Storage.FindTable(FieldTableName);
			const RelationTypeHandle VerseFieldOfHandle = Storage.FindRelationType(VerseFieldOfRelationName);
			const RelationTypeHandle VerseFieldValueOfHandle = Storage.FindRelationType(VerseFieldValueOfRelationName);
			if (FieldTable == InvalidTableHandle || VerseFieldOfHandle == InvalidRelationTypeHandle || VerseFieldValueOfHandle == InvalidRelationTypeHandle)
			{
				return InvalidRowHandle;
			}

			// Checked up front so a bad handle can't leave a half-built Field row behind.
			if ((OwnerRow != InvalidRowHandle && !Storage.IsRowAssigned(OwnerRow))
				|| (ValueRow != InvalidRowHandle && !Storage.IsRowAssigned(ValueRow)))
			{
				return InvalidRowHandle;
			}

			const RowHandle FieldRow = Storage.AddRow(FieldTable);
			Storage.AddColumn(FieldRow, KindTag);
			Storage.AddColumn(FieldRow, FObjectValueNameColumn{ .ObjectValueName = ValueName });

			if (OwnerRow != InvalidRowHandle)
			{
				Storage.CreateRelation(VerseFieldOfHandle, FieldRow, OwnerRow);
			}
			if (ValueRow != InvalidRowHandle)
			{
				Storage.CreateRelation(VerseFieldValueOfHandle, ValueRow, FieldRow);
			}
			return FieldRow;
		}
	}

	TOptional<EVerseAccessLevel> FindAuthoredFieldAccessForTesting(const ICoreProvider& Storage, RowHandle FieldRow, EVerseFieldAccessVerb Verb)
	{
		return Private::FindAuthoredFieldAccess(Storage, FieldRow, Verb);
	}

	TValueOrError<void, UE::UnifiedError::FError> SetAuthoredFieldAccessForTesting(
		ICoreProvider& Storage, RowHandle FieldRow, EVerseFieldAccessVerb Verb, TOptional<EVerseAccessLevel> Access)
	{
		if (!IsFieldRow(Storage, FieldRow))
		{
			return MakeError(NotAFieldRow(FieldRow.AsNumber()));
		}

		Private::WriteAuthoredFieldAccess(Storage, FieldRow, Verb, Access);
		return MakeValue();
	}

	RowHandle AddEntityFieldRowForTesting(ICoreProvider& Storage, RowHandle OwnerRow, RowHandle ValueRow, FName ValueName)
	{
		return Private::AddFieldRowForTesting(Storage, FTedsEntityFieldTag::StaticStruct(), OwnerRow, ValueRow, ValueName);
	}

	RowHandle AddComponentFieldRowForTesting(ICoreProvider& Storage, RowHandle OwnerRow, RowHandle ValueRow, FName ValueName)
	{
		return Private::AddFieldRowForTesting(Storage, FTedsComponentFieldTag::StaticStruct(), OwnerRow, ValueRow, ValueName);
	}
#endif // WITH_AUTOMATION_WORKER
}
