// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsVersePathAccess.h"
#include "Containers/VersePath.h"
#include "DataStorage/MapKey.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Internationalization/Text.h"
#include "IVerseAccessSpecifierProvider.h"
#include "Misc/AssertionMacros.h"
#include "TedsVersePathRegistryColumns.h"
#include "TedsVersePathRegistry.h"
#include "UObject/Class.h"
#include "VerseFields/VerseFieldsAPI.h"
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

	// Why WriteGrants would drop GrantPath, if it would. Sets OutNormalizedPath for a path that starts with '/'.
	TValueOrError<void, UE::UnifiedError::FError> CheckGrantPath(
		ICoreProvider& Storage, bool bAllowsEpicInternalScopes, FStringView GrantPath, FString& OutNormalizedPath)
	{
		// The path doesn't need to be registered yet, but anything that isn't Verse path syntax would mint a stray stub row.
		if (!UE::Core::FVersePath::IsValidFullPath(GrantPath.GetData(), GrantPath.Len()))
		{
			return MakeError(VersePathRegistry::InvalidVersePath(FString(GrantPath)));
		}

		OutNormalizedPath = NormalizeVersePathForLookup(GrantPath);
		if (!bAllowsEpicInternalScopes && VersePathRowUtils::IsEpicInternalAccessAllowedForPath(Storage, OutNormalizedPath))
		{
			return MakeError(VersePathRegistry::EpicInternalScopeGrantNotAllowed(FString(GrantPath)));
		}

		const RowHandle GranteeRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(OutNormalizedPath));
		if (Storage.IsRowAvailable(GranteeRow) && !IsGrantableScopeRow(Storage, GranteeRow))
		{
			return MakeError(VersePathRegistry::NotAGrantableScope(FString(GrantPath)));
		}
		return MakeValue();
	}

	// The Verse keyword, such as epic_internal, for error messages.
	FString GetAccessLevelKeyword(EVerseAccessLevel Level)
	{
		return StaticEnum<EVerseAccessLevel>()->GetDisplayNameTextByValue(static_cast<int64>(Level)).ToString();
	}

	// Why VersePathRow's Setting access can't be Level, if it can't. Every setter checks this before it writes.
	TValueOrError<void, UE::UnifiedError::FError> CheckAccessLevel(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting, TOptional<EVerseAccessLevel> Level)
	{
		TValueOrError<TArray<EVerseAccessLevel>, UE::UnifiedError::FError> AllowedAccessLevels =
			GetAllowedVersePathAccessLevels(Storage, VersePathRow, Setting);
		if (AllowedAccessLevels.HasError())
		{
			return MakeError(AllowedAccessLevels.StealError());
		}
		if (Level.IsSet() && AllowedAccessLevels.GetValue().Contains(Level.GetValue()))
		{
			return MakeValue();
		}

		const FString Path = GetVersePathStringForRow(Storage, VersePathRow).GetValueOr(FString());
		// Named apart from the other levels, since only the row's module decides it.
		if (Level.IsSet() && Level.GetValue() == EVerseAccessLevel::EpicInternal
			&& !IsEpicInternalAccessAllowed(Storage, VersePathRow).GetValueOr(false))
		{
			return MakeError(VersePathRegistry::EpicInternalNotAllowed(Path));
		}
		return MakeError(
			VersePathRegistry::AccessLevelNotAllowed(Path, Level.IsSet() ? GetAccessLevelKeyword(Level.GetValue()) : FString(TEXT("unset"))));
	}

	// Why Access can't be VersePathRow's Setting access, if it can't.
	TValueOrError<void, UE::UnifiedError::FError> CheckAccessSpecifier(ICoreProvider& Storage, RowHandle VersePathRow,
		EVersePathAccessSetting Setting, const FVerseAccessSpecifier& Access, bool bAllowsEpicInternalScopes)
	{
		const TOptional<EVerseAccessLevel> Level = Access.GetAccess();
		TValueOrError<void, UE::UnifiedError::FError> AccessLevelCheck = CheckAccessLevel(Storage, VersePathRow, Setting, Level);
		if (AccessLevelCheck.HasError())
		{
			return AccessLevelCheck;
		}

		const bool bScoped = Level.GetValue() == EVerseAccessLevel::Scoped;
		if (!bScoped && !Access.GetAccessScopes().IsEmpty())
		{
			return MakeError(VersePathRegistry::ScopesNeedScopedAccess(
				GetVersePathStringForRow(Storage, VersePathRow).GetValueOr(FString()), GetAccessLevelKeyword(Level.GetValue())));
		}
		if (bScoped && Access.GetAccessScopes().IsEmpty())
		{
			return MakeError(VersePathRegistry::ScopedAccessNeedsScopes(GetVersePathStringForRow(Storage, VersePathRow).GetValueOr(FString())));
		}

		for (const FString& Scope : Access.GetAccessScopes())
		{
			FString NormalizedScope;
			TValueOrError<void, UE::UnifiedError::FError> ScopeCheck = CheckGrantPath(Storage, bAllowsEpicInternalScopes, Scope, NormalizedScope);
			if (ScopeCheck.HasError())
			{
				return ScopeCheck;
			}
		}
		return MakeValue();
	}

	UE::EntityEditor::VerseFields::EVerseFieldAccessVerb ToFieldAccessVerb(EVerseAccessVerb Verb)
	{
		switch (Verb)
		{
		case EVerseAccessVerb::Read:
			return UE::EntityEditor::VerseFields::EVerseFieldAccessVerb::Read;
		case EVerseAccessVerb::Write:
			return UE::EntityEditor::VerseFields::EVerseFieldAccessVerb::Write;
		case EVerseAccessVerb::Construct:
			return UE::EntityEditor::VerseFields::EVerseFieldAccessVerb::Construct;
		}
		return UE::EntityEditor::VerseFields::EVerseFieldAccessVerb::Read;
	}

	// Writes Level to VersePathRow's Setting column, or removes the column when Level is unset.
	void WriteAccessLevel(ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting, TOptional<EVerseAccessLevel> Level)
	{
		if (Setting == EVersePathAccessSetting::Read)
		{
			if (!Level.IsSet())
			{
				Storage.RemoveColumns<FVersePathReadAccessColumn>(VersePathRow);
			}
			else if (FVersePathReadAccessColumn* ReadColumn = Storage.GetColumn<FVersePathReadAccessColumn>(VersePathRow))
			{
				ReadColumn->ReadAccess = Level.GetValue();
			}
			else
			{
				Storage.AddColumn(VersePathRow, FVersePathReadAccessColumn{.ReadAccess = Level.GetValue()});
			}
		}
		else
		{
			if (!Level.IsSet())
			{
				Storage.RemoveColumns<FVersePathConstructorAccessColumn>(VersePathRow);
			}
			else if (FVersePathConstructorAccessColumn* ConstructColumn = Storage.GetColumn<FVersePathConstructorAccessColumn>(VersePathRow))
			{
				ConstructColumn->ConstructorAccess = Level.GetValue();
			}
			else
			{
				Storage.AddColumn(VersePathRow, FVersePathConstructorAccessColumn{.ConstructorAccess = Level.GetValue()});
			}
		}
	}

	// Replaces VersePathRow's Setting grants with GrantPaths, adding a placeholder row for a path with none. Returns the paths it dropped.
	TValueOrError<TArray<FString>, UE::UnifiedError::FError> WriteGrants(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting, TConstArrayView<FString> GrantPaths)
	{
		const TableHandle DomainTable = Storage.FindTable(VersePathDomainTableName);
		const TableHandle ModuleTable = Storage.FindTable(VersePathModuleTableName);
		const RelationTypeHandle ChildOfRelation = Storage.FindRelationType(VersePathChildOfRelationName);
		const RelationTypeHandle GrantRelation = FindGrantRelation(Storage, Setting);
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
			FString NormalizedGrantPath;
			if (CheckGrantPath(Storage, bAllowsEpicInternalScopes, GrantPath, NormalizedGrantPath).HasError())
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

			if (GranteeRow == InvalidRowHandle || !IsGrantableScopeRow(Storage, GranteeRow))
			{
				DroppedPaths.Add(GrantPath);
				continue;
			}
			// A repeated path in GrantPaths would otherwise create a duplicate edge here.
			VersePathRowUtils::AddGrantRelation(Storage, GrantRelation, VersePathRow, GranteeRow);
		}

		return MakeValue(MoveTemp(DroppedPaths));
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

	TValueOrError<TArray<EVerseAccessLevel>, UE::UnifiedError::FError> GetAllowedVersePathAccessLevels(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting)
	{
		TValueOrError<void, UE::UnifiedError::FError> RowCheck =
			VersePathAccess::Private::ValidateAccessSettingForRow(Storage, VersePathRow, Setting);
		if (RowCheck.HasError())
		{
			return MakeError(RowCheck.StealError());
		}
		// Verse only constructs classes; an interface has no construct access.
		if (Setting == EVersePathAccessSetting::Construct && Storage.HasColumns<FVersePathKindInterfaceTag>(VersePathRow))
		{
			return MakeError(VersePathRegistry::NotConstructible(GetVersePathStringForRow(Storage, VersePathRow).GetValueOr(FString())));
		}

		// Editors only set the access of a class or interface.
		// TODO: Verse also allows access levels on modules and functions, scoped included. Offer them once editors can author and save them.
		if (!IsVerseClassOrInterfaceRow(Storage, VersePathRow))
		{
			return MakeValue(TArray<EVerseAccessLevel>());
		}

		// TODO: Verse also allows protected construction of any class. Offer it once editors can author it.
		// Verse only allows private and protected access inside a class, and editor-authored classes are never nested in one.
		TArray<EVerseAccessLevel> AccessLevels = { EVerseAccessLevel::Public, EVerseAccessLevel::Internal, EVerseAccessLevel::Scoped };
		if (IsEpicInternalAccessAllowed(Storage, VersePathRow).GetValueOr(false))
		{
			AccessLevels.Add(EVerseAccessLevel::EpicInternal);
		}
		return MakeValue(MoveTemp(AccessLevels));
	}

	TValueOrError<void, UE::UnifiedError::FError> SetVersePathAccess(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting, EVerseAccessLevel NewValue)
	{
		TValueOrError<void, UE::UnifiedError::FError> AccessLevelCheck =
			VersePathAccess::Private::CheckAccessLevel(Storage, VersePathRow, Setting, NewValue);
		if (AccessLevelCheck.HasError())
		{
			return AccessLevelCheck;
		}

		VersePathAccess::Private::WriteAccessLevel(Storage, VersePathRow, Setting, NewValue);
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

	TValueOrError<void, UE::UnifiedError::FError> CanGrantVersePathAccess(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting, RowHandle GranteeRow)
	{
		// Only scoped access grants anything.
		TValueOrError<void, UE::UnifiedError::FError> AccessLevelCheck =
			VersePathAccess::Private::CheckAccessLevel(Storage, VersePathRow, Setting, EVerseAccessLevel::Scoped);
		if (AccessLevelCheck.HasError())
		{
			return AccessLevelCheck;
		}
		if (!VersePathRowUtils::IsVersePathRow(Storage, GranteeRow))
		{
			return MakeError(VersePathRegistry::NotAVersePathRow(GranteeRow.AsNumber()));
		}
		if (!VersePathAccess::Private::IsGrantableScopeRow(Storage, GranteeRow))
		{
			return MakeError(VersePathRegistry::NotAGrantableScope(GetVersePathStringForRow(Storage, GranteeRow).GetValueOr(FString())));
		}
		if (IsEpicInternalAccessAllowed(Storage, GranteeRow).GetValueOr(false)
			&& !IsEpicInternalAccessAllowed(Storage, VersePathRow).GetValueOr(false))
		{
			return MakeError(
				VersePathRegistry::EpicInternalScopeGrantNotAllowed(GetVersePathStringForRow(Storage, GranteeRow).GetValueOr(FString())));
		}
		return MakeValue();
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
		// Clearing is always allowed; granting needs scoped access.
		if (!GrantPaths.IsEmpty())
		{
			TValueOrError<void, UE::UnifiedError::FError> AccessLevelCheck =
				VersePathAccess::Private::CheckAccessLevel(Storage, VersePathRow, Setting, EVerseAccessLevel::Scoped);
			if (AccessLevelCheck.HasError())
			{
				return MakeError(AccessLevelCheck.StealError());
			}
		}

		TValueOrError<TArray<FString>, UE::UnifiedError::FError> Result =
			VersePathAccess::Private::WriteGrants(Storage, VersePathRow, Setting, GrantPaths);
		if (Result.HasError())
		{
			return Result;
		}
		Storage.AddColumn<FVersePathAccessAuthoredTag>(VersePathRow);
		return Result;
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
			TValueOrError<void, UE::UnifiedError::FError> GranteeCheck = CanGrantVersePathAccess(Storage, VersePathRow, Setting, NewGrantee);
			if (GranteeCheck.HasError())
			{
				return GranteeCheck;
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
		if (VersePathRowUtils::AddGrantRelation(Storage, GrantRelation, VersePathRow, NewGrantee))
		{
			bChanged = true;
		}

		// Only tag when something changed, so a no-op call can't stop the next Verse compile from updating the row.
		if (bChanged)
		{
			Storage.AddColumn<FVersePathAccessAuthoredTag>(VersePathRow);
		}
		return MakeValue();
	}

	TValueOrError<void, UE::UnifiedError::FError> SetVersePathClassAccess(
		ICoreProvider& Storage, RowHandle ClassRow, const FVerseAccessSpecifier& ReadAccess, const FVerseAccessSpecifier& ConstructAccess)
	{
		const bool bAllowsEpicInternalScopes = IsEpicInternalAccessAllowed(Storage, ClassRow).GetValueOr(false);
		// Construct first, so a row that isn't a class fails with NotConstructible.
		TValueOrError<void, UE::UnifiedError::FError> ConstructCheck = VersePathAccess::Private::CheckAccessSpecifier(
			Storage, ClassRow, EVersePathAccessSetting::Construct, ConstructAccess, bAllowsEpicInternalScopes);
		if (ConstructCheck.HasError())
		{
			return ConstructCheck;
		}
		TValueOrError<void, UE::UnifiedError::FError> ReadCheck = VersePathAccess::Private::CheckAccessSpecifier(
			Storage, ClassRow, EVersePathAccessSetting::Read, ReadAccess, bAllowsEpicInternalScopes);
		if (ReadCheck.HasError())
		{
			return ReadCheck;
		}

		auto ApplySetting = [&Storage, ClassRow](EVersePathAccessSetting Setting, const FVerseAccessSpecifier& Access)
			-> TValueOrError<void, UE::UnifiedError::FError>
		{
			TValueOrError<void, UE::UnifiedError::FError> AccessLevelResult =
				SetVersePathAccess(Storage, ClassRow, Setting, Access.GetAccess().GetValue());
			if (AccessLevelResult.HasError())
			{
				return AccessLevelResult;
			}
			// Always replaced, so the grants of an earlier scoped level don't linger.
			TValueOrError<TArray<FString>, UE::UnifiedError::FError> GrantResult =
				SetVersePathAccessGrants(Storage, ClassRow, Setting, Access.ScopeModulePaths);
			if (GrantResult.HasError())
			{
				return MakeError(GrantResult.StealError());
			}
			// The checks above leave SetVersePathAccessGrants nothing to drop.
			ensure(GrantResult.GetValue().IsEmpty());
			return MakeValue();
		};

		TValueOrError<void, UE::UnifiedError::FError> ReadResult = ApplySetting(EVersePathAccessSetting::Read, ReadAccess);
		if (ReadResult.HasError())
		{
			return ReadResult;
		}
		return ApplySetting(EVersePathAccessSetting::Construct, ConstructAccess);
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

	TValueOrError<FVerseAccessSpecifier, UE::UnifiedError::FError> GetVersePathAccessSpecifier(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting)
	{
		TValueOrError<TOptional<EVerseAccessLevel>, UE::UnifiedError::FError> Level = FindVersePathAccess(Storage, VersePathRow, Setting);
		if (Level.HasError())
		{
			return MakeError(Level.StealError());
		}
		if (!Level.GetValue().IsSet())
		{
			return MakeValue(FVerseAccessSpecifier());
		}
		if (Level.GetValue().GetValue() != EVerseAccessLevel::Scoped)
		{
			return MakeValue(FVerseAccessSpecifier(Level.GetValue().GetValue()));
		}

		TArray<FString> Scopes = GetVersePathAccessGrants(Storage, VersePathRow, Setting).GetValueOr(TArray<FString>());
		// Sorted so a saved prefab doesn't change with relation order.
		Scopes.Sort();
		return MakeValue(FVerseAccessSpecifier(EVerseAccessLevel::Scoped, MoveTemp(Scopes)));
	}
#endif // WITH_EDITOR

	TValueOrError<TArray<EVerseAccessLevel>, UE::UnifiedError::FError> GetAllowedFieldAccessLevels(
		ICoreProvider& Storage, RowHandle FieldRow, EVerseAccessVerb Verb)
	{
		namespace VerseFields = UE::EntityEditor::VerseFields;

		if (!VerseFields::IsFieldRow(Storage, FieldRow))
		{
			return MakeError(VerseFields::NotAFieldRow(FieldRow.AsNumber()));
		}
		if (Verb == EVerseAccessVerb::Write && !VerseFields::IsFieldVar(Storage, FieldRow))
		{
			return MakeError(VerseFields::FieldNotVar(FieldRow.AsNumber()));
		}
		// Editors don't set a field's construct access.
		if (Verb == EVerseAccessVerb::Construct)
		{
			return MakeValue(TArray<EVerseAccessLevel>());
		}

		// TODO: Verse also allows scoped access on a field. Offer it once editors can author its scopes.
		TArray<EVerseAccessLevel> AccessLevels = {
			EVerseAccessLevel::Public, EVerseAccessLevel::Internal, EVerseAccessLevel::Protected, EVerseAccessLevel::Private };
		const RowHandle DeclaringClassRow = ResolveFieldDeclaringClassVersePathRow(Storage, FieldRow).GetValueOr(FTedsRowHandle{});
		if (IsEpicInternalAccessAllowed(Storage, DeclaringClassRow).GetValueOr(false))
		{
			AccessLevels.Add(EVerseAccessLevel::EpicInternal);
		}
		return MakeValue(MoveTemp(AccessLevels));
	}

	TValueOrError<void, UE::UnifiedError::FError> CanSetFieldAccess(
		ICoreProvider& Storage, RowHandle FieldRow, EVerseAccessVerb Verb, EVerseAccessLevel NewValue)
	{
		TValueOrError<TArray<EVerseAccessLevel>, UE::UnifiedError::FError> AllowedAccessLevels = GetAllowedFieldAccessLevels(Storage, FieldRow, Verb);
		if (AllowedAccessLevels.HasError())
		{
			return MakeError(AllowedAccessLevels.StealError());
		}
		if (!AllowedAccessLevels.GetValue().Contains(NewValue))
		{
			// Named apart from the other levels, since only the declaring class's module decides it.
			if (NewValue == EVerseAccessLevel::EpicInternal)
			{
				const RowHandle DeclaringClassRow = ResolveFieldDeclaringClassVersePathRow(Storage, FieldRow).GetValueOr(FTedsRowHandle{});
				const TValueOrError<FString, UE::UnifiedError::FError> DeclaringClassPath = GetVersePathStringForRow(Storage, DeclaringClassRow);
				if (DeclaringClassPath.HasValue())
				{
					return MakeError(VersePathRegistry::EpicInternalNotAllowed(DeclaringClassPath.GetValue()));
				}
			}
			const FString AllowedKeywords = AllowedAccessLevels.GetValue().IsEmpty()
				? FString(TEXT("none"))
				: FString::JoinBy(AllowedAccessLevels.GetValue(), TEXT(", "),
					[](EVerseAccessLevel AccessLevel) -> FString
					{
						return VersePathAccess::Private::GetAccessLevelKeyword(AccessLevel);
					});
			return MakeError(
				VersePathRegistry::FieldAccessLevelNotAllowed(VersePathAccess::Private::GetAccessLevelKeyword(NewValue), AllowedKeywords));
		}
		if (!UE::EntityEditor::VerseFields::IsFieldDeclaredHere(Storage, FieldRow))
		{
			return MakeError(UE::EntityEditor::VerseFields::FieldNotDeclaredHere(FieldRow.AsNumber()));
		}
		return MakeValue();
	}

	TValueOrError<void, UE::UnifiedError::FError> SetFieldAccess(
		ICoreProvider& Storage, RowHandle FieldRow, EVerseAccessVerb Verb, EVerseAccessLevel NewValue)
	{
		TValueOrError<void, UE::UnifiedError::FError> CanSet = CanSetFieldAccess(Storage, FieldRow, Verb, NewValue);
		if (CanSet.HasError())
		{
			return CanSet;
		}
		return UE::EntityEditor::VerseFields::SetFieldAccess(Storage, FieldRow, VersePathAccess::Private::ToFieldAccessVerb(Verb), NewValue);
	}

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

	void SetCompiledVersePathAccessForTesting(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting, const FVerseAccessSpecifier& Access)
	{
		if (!Storage.IsRowAvailable(VersePathRow))
		{
			return;
		}
		VersePathAccess::Private::WriteAccessLevel(Storage, VersePathRow, Setting, Access.GetAccess());
		const TValueOrError<TArray<FString>, UE::UnifiedError::FError> GrantResult =
			VersePathAccess::Private::WriteGrants(Storage, VersePathRow, Setting, Access.GetAccessScopes());
		ensureMsgf(GrantResult.HasValue() && GrantResult.GetValue().IsEmpty(),
			TEXT("SetCompiledVersePathAccessForTesting couldn't grant every scope."));
	}
#endif // WITH_AUTOMATION_WORKER
} // namespace UE::Editor::DataStorage
