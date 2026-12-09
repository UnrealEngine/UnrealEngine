// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AccessSpecifier/FieldAccessUtil.h"

#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Engine/World.h"
#include "Entity.h"
#include "IVerseAccessSpecifierProvider.h"
#include "TedsVersePathAccess.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

DEFINE_LOG_CATEGORY_STATIC(LogFieldAccessUtil, Log, All);

namespace UE::EntityEditor::AccessSpecifier
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::EntityEditor::VerseFields;

	bool CanEditFieldAccessOn(const UObject& Object)
	{
		if (Object.HasAnyFlags(RF_ClassDefaultObject))
		{
			return false;
		}
		// Archetypes are a prefab's authored entities and components.
		if (Object.HasAnyFlags(RF_ArchetypeObject))
		{
			return true;
		}
		// Anything else in the level editor world is an instance placed in a level. It has no field row either; this is a guard.
		const UWorld* World = Object.GetWorld();
		return World == nullptr || World->WorldType != EWorldType::Editor;
	}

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
		EVerseAccessVerb ToVerseAccessVerb(EFieldAccessVerb Verb)
		{
			return Verb == EFieldAccessVerb::Read ? EVerseAccessVerb::Read : EVerseAccessVerb::Write;
		}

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
			return Provider->GetFieldAccessLevel(Storage, Row, ToVerseAccessVerb(Verb)).Get(EVerseAccessLevel::Public);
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
			if (!IsFieldVar(Storage, Target.FieldRow))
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

	TArray<EVerseAccessLevel> GetCommonAllowedAccessLevels(
		ICoreProvider& Storage,
		TConstArrayView<FFieldAccessTarget> Targets,
		EFieldAccessVerb Verb)
	{
		const EVerseAccessVerb AccessVerb = Private::ToVerseAccessVerb(Verb);
		TOptional<TArray<EVerseAccessLevel>> Common;
		for (const FFieldAccessTarget& Target : Targets)
		{
			// Empty for a row that isn't a field, or a let field's write access.
			TArray<EVerseAccessLevel> Allowed =
				GetAllowedFieldAccessLevels(Storage, Target.FieldRow, AccessVerb).GetValueOr(TArray<EVerseAccessLevel>());
			if (!Common.IsSet())
			{
				Common = MoveTemp(Allowed);
				continue;
			}
			Common->RemoveAll([&Allowed](EVerseAccessLevel AccessLevel) -> bool
			{
				return !Allowed.Contains(AccessLevel);
			});
		}
		return Common.Get(TArray<EVerseAccessLevel>());
	}

	TValueOrError<void, UE::UnifiedError::FError> ApplyFieldAccess(
		ICoreProvider& Storage,
		UObject& ValueObject,
		RowHandle FieldRow,
		EVerseAccessVerb Verb,
		EVerseAccessLevel NewValue)
	{
		// Checked before Modify() so a refused row doesn't dirty the transaction. The greyed-out combo is an affordance; this is the
		// enforcement.
		TValueOrError<void, UE::UnifiedError::FError> CanSet = CanSetFieldAccess(Storage, FieldRow, Verb, NewValue);
		if (CanSet.HasError())
		{
			return CanSet;
		}

		// Modify() first: snapshots the object (and its FactoryTransactionAnnotation, which
		// captures the Field row's pre-edit state) into the open transaction.
		ValueObject.Modify();

		TValueOrError<void, UE::UnifiedError::FError> SetResult = UE::Editor::DataStorage::SetFieldAccess(Storage, FieldRow, Verb, NewValue);
		// Checked above, so a failure here is unexpected. Skip the subobject so it can't disagree with the row.
		if (!ensureMsgf(SetResult.HasValue(), TEXT("ApplyFieldAccess: %s"), *SetResult.GetError().GetErrorMessage().ToString()))
		{
			return SetResult;
		}

		if (Verb == EVerseAccessVerb::Read)
		{
			if (UBaseVerseSubobject* Subobject = Cast<UBaseVerseSubobject>(&ValueObject))
			{
				UE::SceneGraphAPI::EditOwningFieldAccessSpecifier(Subobject, FVerseAccessSpecifier(NewValue));
			}
		}
		return MakeValue();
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

			const TValueOrError<void, UE::UnifiedError::FError> Result =
				ApplyFieldAccess(Storage, *Object, Target.FieldRow, Private::ToVerseAccessVerb(Verb), NewValue);
			if (Result.HasError())
			{
				UE_LOGF(LogFieldAccessUtil, Warning, "ApplyAccess: Skipping %ls: %ls", *GetPathNameSafe(Object),
					*Result.GetError().CreateErrorMessage().ToString());
			}
		}
	}
}
