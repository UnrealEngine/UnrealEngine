// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsVersePathAccess.h"
#include "DataStorage/MapKey.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "TedsVersePathRegistryColumns.h"
#include "TedsVersePathRegistry.h"
#include "VersePathRowUtils.h"

namespace UE::Editor::DataStorage::VersePathAccess::Private
{
	RelationTypeHandle FindGrantRelation(ICoreProvider& Storage, EVersePathAccessSetting Setting)
	{
		const FName RelationName = (Setting == EVersePathAccessSetting::Read)
			? VersePathGrantsReadAccessRelationName
			: VersePathGrantsConstructionAccessRelationName;
		return Storage.FindRelationType(RelationName);
	}

	// Returns why VersePathRow can't have Setting access, if it can't. Classes and interfaces have both settings; modules, fields and functions
	// only have Read.
	TValueOrError<void, UE::UnifiedError::FError> ValidateAccessSettingForRow(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting)
	{
		if (!VersePathRowUtils::IsVersePathRow(Storage, VersePathRow))
		{
			return MakeError(VersePathRegistry::NotAVersePathRow(VersePathRow.AsNumber()));
		}
		if (IsVerseClassOrInterfaceRow(Storage, VersePathRow))
		{
			return MakeValue();
		}
		if (!Storage.HasColumns<FVersePathKindModuleTag>(VersePathRow)
			&& !Storage.HasColumns<FVersePathKindFieldTag>(VersePathRow)
			&& !Storage.HasColumns<FVersePathKindFunctionTag>(VersePathRow))
		{
			return MakeError(VersePathRegistry::NoAccessLevel(GetVersePathStringForRow(Storage, VersePathRow).GetValueOr(FString())));
		}
		if (Setting == EVersePathAccessSetting::Construct)
		{
			return MakeError(VersePathRegistry::NotConstructible(GetVersePathStringForRow(Storage, VersePathRow).GetValueOr(FString())));
		}
		return MakeValue();
	}

	// Only a module or a domain can be granted access.
	bool IsGrantableScopeRow(ICoreProvider& Storage, RowHandle Row)
	{
		return Storage.HasColumns<FVersePathKindModuleTag>(Row) || Storage.HasColumns<FVersePathKindDomainTag>(Row);
	}
} // namespace UE::Editor::DataStorage::VersePathAccess::Private

namespace UE::Editor::DataStorage
{
	TValueOrError<bool, UE::UnifiedError::FError> IsEpicInternalAccessAllowed(ICoreProvider& Storage, RowHandle VersePathRow)
	{
		if (!VersePathRowUtils::IsVersePathRow(Storage, VersePathRow))
		{
			return MakeError(VersePathRegistry::NotAVersePathRow(VersePathRow.AsNumber()));
		}

		const RelationTypeHandle ChildOf = Storage.FindRelationType(VersePathChildOfRelationName);
		if (ChildOf == InvalidRelationTypeHandle)
		{
			return MakeError(VersePathRegistry::RegistryNotReady());
		}

		// Walk up VersePathChildOf looking for the tag. The depth bound guards against cycles.
		RowHandle Current = VersePathRow;
		for (int32 Depth = 0; Depth < VersePathMaxAncestorDepth && Storage.IsRowAvailable(Current); ++Depth)
		{
			if (Storage.HasColumns<FVersePathEpicInternalTag>(Current))
			{
				return MakeValue(true);
			}
			Current = Storage.GetRelationObject(ChildOf, Current);
		}

		return MakeValue(false);
	}

	TValueOrError<bool, UE::UnifiedError::FError> IsVersePathAccessAuthored(ICoreProvider& Storage, RowHandle VersePathRow)
	{
		if (!VersePathRowUtils::IsVersePathRow(Storage, VersePathRow))
		{
			return MakeError(VersePathRegistry::NotAVersePathRow(VersePathRow.AsNumber()));
		}
		return MakeValue(Storage.HasColumns<FVersePathAccessAuthoredTag>(VersePathRow));
	}

	TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> GetVersePathAccess(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting)
	{
		TValueOrError<void, UE::UnifiedError::FError> RowCheck =
			VersePathAccess::Private::ValidateAccessSettingForRow(Storage, VersePathRow, Setting);
		if (RowCheck.HasError())
		{
			return MakeError(RowCheck.StealError());
		}

		if (Setting == EVersePathAccessSetting::Read)
		{
			if (const FVersePathReadAccessColumn* Column = Storage.GetColumn<FVersePathReadAccessColumn>(VersePathRow))
			{
				return MakeValue(Column->ReadAccess);
			}

			// Same fallback the provider uses: a top-level row is public, anything nested is internal.
			const RelationTypeHandle ChildOf = Storage.FindRelationType(VersePathChildOfRelationName);
			if (ChildOf == InvalidRelationTypeHandle)
			{
				return MakeError(VersePathRegistry::RegistryNotReady());
			}
			const RowHandle Parent = Storage.GetRelationObject(ChildOf, VersePathRow);
			return MakeValue(Parent == InvalidRowHandle || Storage.HasColumns<FVersePathKindRootTag>(Parent)
				? EVerseAccessLevel::Public
				: EVerseAccessLevel::Internal);
		}

		const FVersePathConstructorAccessColumn* Column = Storage.GetColumn<FVersePathConstructorAccessColumn>(VersePathRow);
		if (Column == nullptr)
		{
			return MakeError(VersePathRegistry::NotConstructible(GetVersePathStringForRow(Storage, VersePathRow).GetValueOr(FString())));
		}
		return MakeValue(Column->ConstructorAccess);
	}

	TValueOrError<void, UE::UnifiedError::FError> SetVersePathAccess(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting, EVerseAccessLevel NewValue)
	{
		TValueOrError<void, UE::UnifiedError::FError> RowCheck =
			VersePathAccess::Private::ValidateAccessSettingForRow(Storage, VersePathRow, Setting);
		if (RowCheck.HasError())
		{
			return RowCheck;
		}

		// EpicInternal is only ever a legal value on a row whose own module is Epic-owned.
		if (NewValue == EVerseAccessLevel::EpicInternal && !IsEpicInternalAccessAllowed(Storage, VersePathRow).GetValueOr(false))
		{
			return MakeError(VersePathRegistry::EpicInternalNotAllowed(GetVersePathStringForRow(Storage, VersePathRow).GetValueOr(FString())));
		}

		if (Setting == EVersePathAccessSetting::Read)
		{
			if (FVersePathReadAccessColumn* ReadColumn = Storage.GetColumn<FVersePathReadAccessColumn>(VersePathRow))
			{
				ReadColumn->ReadAccess = NewValue;
			}
			else
			{
				Storage.AddColumn(VersePathRow, FVersePathReadAccessColumn{.ReadAccess = NewValue});
			}
		}
		else
		{
			if (FVersePathConstructorAccessColumn* ConstructColumn = Storage.GetColumn<FVersePathConstructorAccessColumn>(VersePathRow))
			{
				ConstructColumn->ConstructorAccess = NewValue;
			}
			else
			{
				Storage.AddColumn(VersePathRow, FVersePathConstructorAccessColumn{.ConstructorAccess = NewValue});
			}
		}
		Storage.AddColumn<FVersePathAccessAuthoredTag>(VersePathRow);
		return MakeValue();
	}

	TValueOrError<TArray<FString>, UE::UnifiedError::FError> GetVersePathAccessGrants(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting)
	{
		TValueOrError<TArray<RowHandle>, UE::UnifiedError::FError> Grantees = GetVersePathAccessGranteeRows(Storage, VersePathRow, Setting);
		if (Grantees.HasError())
		{
			return MakeError(Grantees.StealError());
		}

		TArray<FString> Paths;
		for (const RowHandle Grantee : Grantees.GetValue())
		{
			FString Path = GetVersePathStringForRow(Storage, Grantee).GetValueOr(FString());
			if (!Path.IsEmpty())
			{
				Paths.Add(MoveTemp(Path));
			}
		}
		return MakeValue(MoveTemp(Paths));
	}

	TValueOrError<TArray<RowHandle>, UE::UnifiedError::FError> GetVersePathAccessGranteeRows(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting)
	{
		TValueOrError<void, UE::UnifiedError::FError> RowCheck =
			VersePathAccess::Private::ValidateAccessSettingForRow(Storage, VersePathRow, Setting);
		if (RowCheck.HasError())
		{
			return MakeError(RowCheck.StealError());
		}

		const RelationTypeHandle GrantRelation = VersePathAccess::Private::FindGrantRelation(Storage, Setting);
		if (GrantRelation == InvalidRelationTypeHandle)
		{
			return MakeError(VersePathRegistry::RegistryNotReady());
		}

		TArray<RowHandle> Grantees;
		Storage.GetRelationObjects(GrantRelation, VersePathRow, Grantees);
		return MakeValue(MoveTemp(Grantees));
	}

	TValueOrError<TArray<FString>, UE::UnifiedError::FError> SetVersePathAccessGrants(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting, const TArray<FString>& GrantPaths)
	{
		TValueOrError<void, UE::UnifiedError::FError> RowCheck =
			VersePathAccess::Private::ValidateAccessSettingForRow(Storage, VersePathRow, Setting);
		if (RowCheck.HasError())
		{
			return MakeError(RowCheck.StealError());
		}

		const TableHandle DomainTable = Storage.FindTable(VersePathDomainTableName);
		const TableHandle ModuleTable = Storage.FindTable(VersePathModuleTableName);
		const RelationTypeHandle ChildOfRelation = Storage.FindRelationType(VersePathChildOfRelationName);
		const RelationTypeHandle GrantRelation = VersePathAccess::Private::FindGrantRelation(Storage, Setting);
		if (DomainTable == InvalidTableHandle || ModuleTable == InvalidTableHandle || ChildOfRelation == InvalidRelationTypeHandle
			|| GrantRelation == InvalidRelationTypeHandle)
		{
			return MakeError(VersePathRegistry::RegistryNotReady());
		}

		VersePathRowUtils::ClearRelationsWhereSubject(Storage, GrantRelation, VersePathRow);

		const bool bAllowsEpicInternalScopes = IsEpicInternalAccessAllowed(Storage, VersePathRow).GetValueOr(false);
		TArray<FString> DroppedPaths;
		for (const FString& GrantPath : GrantPaths)
		{
			// Same rule as ResolveVersePathRow; anything else would mint a stray stub row.
			if (!GrantPath.StartsWith(TEXT("/")))
			{
				DroppedPaths.Add(GrantPath);
				continue;
			}

			const FString NormalizedGrantPath = NormalizeVersePathForLookup(GrantPath);
			if (!bAllowsEpicInternalScopes && VersePathRowUtils::IsEpicInternalAccessAllowedForPath(Storage, NormalizedGrantPath))
			{
				DroppedPaths.Add(GrantPath);
				continue;
			}

			RowHandle GranteeRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(NormalizedGrantPath));
			if (!Storage.IsRowAvailable(GranteeRow))
			{
				GranteeRow = VersePathRowUtils::FindOrAddStubRow(Storage, DomainTable, ModuleTable, NormalizedGrantPath);
				VersePathRowUtils::EnsureAncestorChain(Storage, DomainTable, ModuleTable, ChildOfRelation, NormalizedGrantPath, GranteeRow);
			}

			if (GranteeRow == InvalidRowHandle || !VersePathAccess::Private::IsGrantableScopeRow(Storage, GranteeRow))
			{
				DroppedPaths.Add(GrantPath);
				continue;
			}
			// A repeated path in GrantPaths would otherwise create a duplicate edge here.
			if (!Storage.HasRelation(GrantRelation, VersePathRow, GranteeRow))
			{
				Storage.CreateRelation(GrantRelation, VersePathRow, GranteeRow);
			}
		}

		Storage.AddColumn<FVersePathAccessAuthoredTag>(VersePathRow);
		return MakeValue(MoveTemp(DroppedPaths));
	}

	TValueOrError<void, UE::UnifiedError::FError> ReplaceVersePathAccessGrant(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting, RowHandle OldGrantee, RowHandle NewGrantee)
	{
		TValueOrError<void, UE::UnifiedError::FError> RowCheck =
			VersePathAccess::Private::ValidateAccessSettingForRow(Storage, VersePathRow, Setting);
		if (RowCheck.HasError())
		{
			return RowCheck;
		}

		if (OldGrantee == NewGrantee)
		{
			return MakeValue();
		}

		if (NewGrantee != InvalidRowHandle)
		{
			if (!VersePathRowUtils::IsVersePathRow(Storage, NewGrantee))
			{
				return MakeError(VersePathRegistry::NotAVersePathRow(NewGrantee.AsNumber()));
			}
			if (!VersePathAccess::Private::IsGrantableScopeRow(Storage, NewGrantee))
			{
				return MakeError(VersePathRegistry::NotAGrantableScope(GetVersePathStringForRow(Storage, NewGrantee).GetValueOr(FString())));
			}
			if (IsEpicInternalAccessAllowed(Storage, NewGrantee).GetValueOr(false)
				&& !IsEpicInternalAccessAllowed(Storage, VersePathRow).GetValueOr(false))
			{
				return MakeError(
					VersePathRegistry::EpicInternalScopeGrantNotAllowed(GetVersePathStringForRow(Storage, NewGrantee).GetValueOr(FString())));
			}
		}

		const RelationTypeHandle GrantRelation = VersePathAccess::Private::FindGrantRelation(Storage, Setting);
		if (GrantRelation == InvalidRelationTypeHandle)
		{
			return MakeError(VersePathRegistry::RegistryNotReady());
		}

		bool bChanged = false;
		if (OldGrantee != InvalidRowHandle && Storage.IsRowAvailable(OldGrantee)
			&& Storage.HasRelation(GrantRelation, VersePathRow, OldGrantee))
		{
			Storage.DestroyRelation(GrantRelation, VersePathRow, OldGrantee);
			bChanged = true;
		}
		// CreateRelation doesn't dedupe; guard against re-adding an existing grant.
		if (NewGrantee != InvalidRowHandle && !Storage.HasRelation(GrantRelation, VersePathRow, NewGrantee))
		{
			Storage.CreateRelation(GrantRelation, VersePathRow, NewGrantee);
			bChanged = true;
		}

		// Only tag when something changed, so a no-op call can't stop the next Verse compile from updating the row.
		if (bChanged)
		{
			Storage.AddColumn<FVersePathAccessAuthoredTag>(VersePathRow);
		}
		return MakeValue();
	}

#if WITH_EDITOR
	TValueOrError<TOptional<EVerseAccessLevel>, UE::UnifiedError::FError> FindVersePathAccess(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting)
	{
		TValueOrError<void, UE::UnifiedError::FError> RowCheck =
			VersePathAccess::Private::ValidateAccessSettingForRow(Storage, VersePathRow, Setting);
		if (RowCheck.HasError())
		{
			return MakeError(RowCheck.StealError());
		}

		if (Setting == EVersePathAccessSetting::Read)
		{
			const FVersePathReadAccessColumn* Column = Storage.GetColumn<FVersePathReadAccessColumn>(VersePathRow);
			return MakeValue(Column ? TOptional<EVerseAccessLevel>(Column->ReadAccess) : TOptional<EVerseAccessLevel>());
		}
		const FVersePathConstructorAccessColumn* Column = Storage.GetColumn<FVersePathConstructorAccessColumn>(VersePathRow);
		return MakeValue(Column ? TOptional<EVerseAccessLevel>(Column->ConstructorAccess) : TOptional<EVerseAccessLevel>());
	}
#endif // WITH_EDITOR

#if WITH_AUTOMATION_WORKER
	void SetVersePathAccessAuthoredForTesting(ICoreProvider& Storage, RowHandle VersePathRow, bool bAuthored)
	{
		if (!Storage.IsRowAvailable(VersePathRow))
		{
			return;
		}
		if (bAuthored)
		{
			Storage.AddColumn<FVersePathAccessAuthoredTag>(VersePathRow);
		}
		else
		{
			Storage.RemoveColumns<FVersePathAccessAuthoredTag>(VersePathRow);
		}
	}

	void ClearVersePathAccessForTesting(ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting)
	{
		if (!Storage.IsRowAvailable(VersePathRow))
		{
			return;
		}
		if (Setting == EVersePathAccessSetting::Read)
		{
			Storage.RemoveColumns<FVersePathReadAccessColumn>(VersePathRow);
		}
		else
		{
			Storage.RemoveColumns<FVersePathConstructorAccessColumn>(VersePathRow);
		}
	}
#endif // WITH_AUTOMATION_WORKER
} // namespace UE::Editor::DataStorage
