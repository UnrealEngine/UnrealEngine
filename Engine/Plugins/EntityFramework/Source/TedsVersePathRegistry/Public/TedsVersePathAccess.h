// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "Experimental/UnifiedError/UnifiedError.h"
#include "Misc/Build.h"
#include "Misc/Optional.h"
#include "TedsVersePathRegistry.h"
#include "Templates/ValueOrError.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

#define UE_API TEDSVERSEPATHREGISTRY_API

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	enum class EVerseAccessVerb : uint8;

	/**
	 * True when VersePathRow or one of its parents is Epic-internal, i.e. EpicInternal is a legal access level on it. Returns
	 * NotAVersePathRow when VersePathRow isn't a live Verse path row, or RegistryNotReady.
	 */
	UE_INTERNAL UE_API TValueOrError<bool, UE::UnifiedError::FError> IsEpicInternalAccessAllowed(ICoreProvider& Storage, RowHandle VersePathRow);

	/**
	 * True when VersePathRow's access was set by a user, so a Verse compile won't overwrite it. Returns NotAVersePathRow when VersePathRow
	 * isn't a live Verse path row.
	 */
	UE_INTERNAL UE_API TValueOrError<bool, UE::UnifiedError::FError> IsVersePathAccessAuthored(ICoreProvider& Storage, RowHandle VersePathRow);

	/**
	 * Which access level the functions below read or set. Classes and interfaces have both; modules, functions and fields only have Read.
	 * Every function below that takes a VersePathRow returns NotAVersePathRow when it isn't a live Verse path row, NoAccessLevel when it has
	 * no access level (a domain, alias or the root), NotConstructible for Construct on anything but a class or interface, and
	 * RegistryNotReady when the registry isn't registered yet.
	 */
	enum class EVersePathAccessSetting : uint8
	{
		Read,
		Construct
	};

	/**
	 * VersePathRow's access level for Setting. A Read level that was never set falls back to Public for a top-level row and Internal
	 * otherwise. Also returns NotConstructible for a class that has no constructor access.
	 */
	UE_INTERNAL UE_API TValueOrError<EVerseAccessLevel, UE::UnifiedError::FError> GetVersePathAccess(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting);

	/**
	 * The access levels editors offer for a class or interface row's Setting access, in display order: the ones Verse allows there that editors can
	 * author so far. Empty for any other row. Also returns NotConstructible for Construct on an interface.
	 */
	UE_INTERNAL UE_API TValueOrError<TArray<EVerseAccessLevel>, UE::UnifiedError::FError> GetAllowedVersePathAccessLevels(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting);

	/**
	 * Sets VersePathRow's access level for Setting and marks it authored. Also returns AccessLevelNotAllowed for a level
	 * GetAllowedVersePathAccessLevels doesn't list, or EpicInternalNotAllowed when that level is epic_internal.
	 */
	UE_INTERNAL UE_API TValueOrError<void, UE::UnifiedError::FError> SetVersePathAccess(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting, EVerseAccessLevel NewValue);

	/** The paths granted Setting access to VersePathRow; only meaningful when that access level is Scoped. */
	UE_INTERNAL UE_API TValueOrError<TArray<FString>, UE::UnifiedError::FError> GetVersePathAccessGrants(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting);

	/** GetVersePathAccessGrants, returning the grantee rows instead of their paths. */
	UE_INTERNAL UE_API TValueOrError<TArray<RowHandle>, UE::UnifiedError::FError> GetVersePathAccessGranteeRows(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting);

	/**
	 * Whether ReplaceVersePathAccessGrant would accept GranteeRow as NewGrantee, with the error it would return if not: AccessLevelNotAllowed
	 * when VersePathRow's Setting access can't be scoped, NotAVersePathRow when GranteeRow isn't a live Verse path row, NotAGrantableScope
	 * when it isn't a module or domain, and EpicInternalScopeGrantNotAllowed when it's an epic_internal scope and VersePathRow isn't
	 * Epic-internal.
	 */
	UE_INTERNAL UE_API TValueOrError<void, UE::UnifiedError::FError> CanGrantVersePathAccess(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting, RowHandle GranteeRow);

	/**
	 * Replaces VersePathRow's Setting grants with GrantPaths and marks the row authored. A path with no row yet gets a placeholder row.
	 * Returns the paths it dropped: ones that don't start with '/', ones whose row isn't a module or domain (such as the root "/"), and
	 * epic_internal scopes when VersePathRow isn't Epic-internal. Also returns AccessLevelNotAllowed when GrantPaths isn't empty and
	 * VersePathRow's Setting access can't be scoped.
	 */
	UE_INTERNAL UE_API TValueOrError<TArray<FString>, UE::UnifiedError::FError> SetVersePathAccessGrants(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting, const TArray<FString>& GrantPaths);

	/**
	 * Swaps one Setting grant on VersePathRow from OldGrantee to NewGrantee. Pass InvalidRowHandle for either side to only add or only
	 * remove. Marks the row authored only when a grant actually changed. Also returns CanGrantVersePathAccess's error for NewGrantee.
	 */
	UE_INTERNAL UE_API TValueOrError<void, UE::UnifiedError::FError> ReplaceVersePathAccessGrant(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting, RowHandle OldGrantee, RowHandle NewGrantee);

	/**
	 * Sets a class row's Read and Construct access with their scopes, and marks it authored. Both are checked first, so an error changes
	 * nothing: SetVersePathAccess's errors for a level, ScopesNeedScopedAccess or ScopedAccessNeedsScopes when the scopes don't fit the
	 * level, the reason SetVersePathAccessGrants would drop a scope, and NotConstructible for a row that isn't a class, interfaces included.
	 */
	UE_INTERNAL UE_API TValueOrError<void, UE::UnifiedError::FError> SetVersePathClassAccess(
		ICoreProvider& Storage, RowHandle ClassRow, const FVerseAccessSpecifier& ReadAccess, const FVerseAccessSpecifier& ConstructAccess);

#if WITH_EDITOR
	/** For editor UI that shows whether a level was set: VersePathRow's own level for Setting, unset where GetVersePathAccess would fall back. */
	UE_INTERNAL UE_API TValueOrError<TOptional<EVerseAccessLevel>, UE::UnifiedError::FError> FindVersePathAccess(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting);

	/** FindVersePathAccess's level with its scopes, sorted. The level is unset where FindVersePathAccess's is. */
	UE_INTERNAL UE_API TValueOrError<FVerseAccessSpecifier, UE::UnifiedError::FError> GetVersePathAccessSpecifier(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting);
#endif // WITH_EDITOR

	// Entity and component field rows. VerseFieldsAPI stores them, but the Verse access rules need the declaring class from the registry, so
	// they're checked here, and SetFieldAccess checks them before it writes.

	/**
	 * The access levels editors offer for an entity or component field's Verb access, in display order: the ones Verse allows on a field that
	 * editors can author so far, plus epic_internal when the class declaring the field is Epic-internal. Empty for Construct. Returns
	 * NotAFieldRow when FieldRow isn't a field row, and FieldNotVar for Write on a let-bound field.
	 */
	UE_INTERNAL UE_API TValueOrError<TArray<EVerseAccessLevel>, UE::UnifiedError::FError> GetAllowedFieldAccessLevels(
		ICoreProvider& Storage, RowHandle FieldRow, EVerseAccessVerb Verb);

	/**
	 * Whether SetFieldAccess would set FieldRow's Verb access to NewValue, with the error it would return if not: GetAllowedFieldAccessLevels's
	 * errors, EpicInternalNotAllowed for epic_internal when the declaring class isn't Epic-internal, FieldAccessLevelNotAllowed for any other
	 * level it doesn't list, and FieldNotDeclaredHere for a field only its declaration can set.
	 */
	UE_INTERNAL UE_API TValueOrError<void, UE::UnifiedError::FError> CanSetFieldAccess(
		ICoreProvider& Storage, RowHandle FieldRow, EVerseAccessVerb Verb, EVerseAccessLevel NewValue);

	/**
	 * Sets FieldRow's Verb access to NewValue once CanSetFieldAccess allows it, so an error changes nothing. Callers should use this rather
	 * than VerseFields::SetFieldAccess, which doesn't check the level.
	 */
	UE_INTERNAL UE_API TValueOrError<void, UE::UnifiedError::FError> SetFieldAccess(
		ICoreProvider& Storage, RowHandle FieldRow, EVerseAccessVerb Verb, EVerseAccessLevel NewValue);

#if WITH_AUTOMATION_WORKER
	/** Sets or clears VersePathRow's authored flag without touching its access levels, for tests that stage compiled rows. */
	UE_INTERNAL UE_API void SetVersePathAccessAuthoredForTesting(ICoreProvider& Storage, RowHandle VersePathRow, bool bAuthored);

	/**
	 * Writes Access to VersePathRow's Setting as a compile would, for tests that stage compiled rows: without the editor checks and without
	 * marking the row authored. An unset level removes the row's level, and Access's scopes replace its grants.
	 */
	UE_INTERNAL UE_API void SetCompiledVersePathAccessForTesting(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting, const FVerseAccessSpecifier& Access);
#endif // WITH_AUTOMATION_WORKER
} // namespace UE::Editor::DataStorage

#undef UE_API
