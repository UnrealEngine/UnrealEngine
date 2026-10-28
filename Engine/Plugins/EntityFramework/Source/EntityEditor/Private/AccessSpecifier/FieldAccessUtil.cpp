// Copyright Epic Games, Inc. All Rights Reserved.

#include "AccessSpecifier/FieldAccessUtil.h"

#include "DataStorage/Features.h"
#include "Elements/Columns/TedsVersePathRegistryColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Entity.h"
#include "IVerseAccessSpecifierProvider.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "VerseFields/VerseFieldsColumns.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

DEFINE_LOG_CATEGORY_STATIC(LogFieldAccessUtil, Log, All);

namespace UE::EntityEditor::AccessSpecifier
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::EntityEditor::VerseFields;

	TArray<FFieldAccessTarget> ResolveFieldAccessTargets(
		ICoreProvider& Storage,
		TConstArrayView<TWeakObjectPtr<UObject>> Objects)
	{
		TArray<FFieldAccessTarget> Targets;

		ICompatibilityProvider* Compatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
		if (!Compatibility)
		{
			return Targets;
		}

		for (const TWeakObjectPtr<UObject>& WeakObject : Objects)
		{
			UObject* Object = WeakObject.Get();
			if (!Object)
			{
				continue;
			}
			const RowHandle ValueRow = Compatibility->FindRowWithCompatibleObject(Object);
			const RowHandle FieldRow = FindFieldRowForValue(Storage, ValueRow);
			if (FieldRow == InvalidRowHandle)
			{
				continue;
			}
			const bool bAlreadyPresent = Targets.ContainsByPredicate(
				[FieldRow](const FFieldAccessTarget& Target) { return Target.FieldRow == FieldRow; });
			if (!bAlreadyPresent)
			{
				Targets.Add(FFieldAccessTarget{ Object, FieldRow });
			}
		}
		return Targets;
	}

	namespace Private
	{
		// The level Row resolves to, which is not the level stored on Row: a row with no access column of
		// its own inherits from the archetype declaring the field, and the provider does that walk. Public
		// when nothing in the chain declares the verb, matching the columns' default.
		EVerseAccessLevel ResolveAccessValue(ICoreProvider& Storage, RowHandle Row, EFieldAccessVerb Verb)
		{
			IVerseAccessSpecifierProvider* Provider = GetVerseAccessSpecifierProvider();
			if (Provider == nullptr)
			{
				return EVerseAccessLevel::Public;
			}
			const EVerseAccessVerb ProviderVerb = Verb == EFieldAccessVerb::Read
				? EVerseAccessVerb::Read
				: EVerseAccessVerb::Write;
			return Provider->GetFieldAccessLevel(Storage, Row, ProviderVerb).Get(EVerseAccessLevel::Public);
		}

		// Upserts a single-member column carrying NewValue. AddColumn overwrites an existing column,
		// so no get-or-create branch is needed.
		template <typename ColumnType, typename ValueType>
		void SetColumnValue(ICoreProvider& Storage, RowHandle Row, ValueType ColumnType::* Member, ValueType NewValue)
		{
			ColumnType NewColumn{};
			NewColumn.*Member = NewValue;
			Storage.AddColumn(Row, MoveTemp(NewColumn));
		}
	}

	TOptional<EVerseAccessLevel> ComputeCommonAccess(
		ICoreProvider& Storage,
		TConstArrayView<FFieldAccessTarget> Targets,
		EFieldAccessVerb Verb)
	{
		TOptional<EVerseAccessLevel> Common;
		for (const FFieldAccessTarget& Target : Targets)
		{
			const EVerseAccessLevel Value = Private::ResolveAccessValue(Storage, Target.FieldRow, Verb);
			if (!Common.IsSet())
			{
				Common = Value;
			}
			else if (Common.GetValue() != Value)
			{
				return TOptional<EVerseAccessLevel>{}; // Mixed.
			}
		}
		return Common;
	}

	bool AllTargetsAreVar(
		ICoreProvider& Storage,
		TConstArrayView<FFieldAccessTarget> Targets)
	{
		if (Targets.IsEmpty())
		{
			return false;
		}
		for (const FFieldAccessTarget& Target : Targets)
		{
			if (!Storage.HasColumns<FVerseIsVarTag>(Target.FieldRow))
			{
				return false;
			}
		}
		return true;
	}

	bool AllTargetsDeclaredHere(
		ICoreProvider& Storage,
		TConstArrayView<FFieldAccessTarget> Targets)
	{
		if (Targets.IsEmpty())
		{
			return false;
		}
		for (const FFieldAccessTarget& Target : Targets)
		{
			if (!IsFieldDeclaredHere(Storage, Target.FieldRow))
			{
				return false;
			}
		}
		return true;
	}

	bool AllScopesAllowEpicInternal(
		ICoreProvider& Storage,
		TConstArrayView<FFieldAccessTarget> Targets)
	{
		if (Targets.IsEmpty())
		{
			return false;
		}

		const RelationTypeHandle ChildOfHandle = Storage.FindRelationType(VersePathChildOfRelationName);
		if (ChildOfHandle == InvalidRelationTypeHandle)
		{
			return false;
		}

		for (const FFieldAccessTarget& Target : Targets)
		{
			// Field row -> owning entity's declaring class Verse path row.
			RowHandle Current = ResolveFieldDeclaringClassVersePathRow(Storage, Target.FieldRow);
			if (Current == InvalidRowHandle)
			{
				return false;
			}

			// Walk up looking for the tag, same bounded walk as SVerseAccessSpecifierCombo::ScopeAllowsEpicInternal
			bool bAllowed = false;
			for (int32 Depth = 0; Depth < VersePathMaxAncestorDepth && Storage.IsRowAvailable(Current); ++Depth)
			{
				if (Storage.HasColumns<FVersePathEpicInternalTag>(Current))
				{
					bAllowed = true;
					break;
				}
				Current = Storage.GetRelationObject(ChildOfHandle, Current);
			}
			if (!bAllowed)
			{
				return false;
			}
		}
		return true;
	}

	void ApplyAccess(
		ICoreProvider& Storage,
		TConstArrayView<FFieldAccessTarget> Targets,
		EFieldAccessVerb Verb,
		EVerseAccessLevel NewValue)
	{
		for (const FFieldAccessTarget& Target : Targets)
		{
			UObject* Object = Target.ValueObject.Get();
			if (!Object || !Storage.IsRowAssigned(Target.FieldRow))
			{
				continue;
			}

			// A column on an inherited row would make it claim the declaration site, so
			// FindFieldAccessSource would stop walking there. The greyed-out combo is an affordance;
			// this is the enforcement.
			if (!IsFieldDeclaredHere(Storage, Target.FieldRow))
			{
				UE_LOGF(LogFieldAccessUtil, Warning,
					"ApplyAccess: Field row %" UINT64_FMT " (%ls) does not declare its Verse field; refusing to author an access specifier on it.",
					Target.FieldRow.AsNumber(), *GetPathNameSafe(Object));
				continue;
			}

			// Modify() first: snapshots the object (and its FactoryTransactionAnnotation, which
			// captures the Field row's pre-edit state) into the open transaction.
			Object->Modify();

			if (Verb == EFieldAccessVerb::Read)
			{
				Private::SetColumnValue(Storage, Target.FieldRow, &FVerseReadAccessColumn::ReadAccess, NewValue);
				if (UBaseVerseSubobject* Subobject = Cast<UBaseVerseSubobject>(Object))
				{
					UE::SceneGraphAPI::EditOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(NewValue));
				}
			}
			else
			{
				Private::SetColumnValue(Storage, Target.FieldRow, &FVerseWriteAccessColumn::WriteAccess, NewValue);
			}
		}
	}
}
