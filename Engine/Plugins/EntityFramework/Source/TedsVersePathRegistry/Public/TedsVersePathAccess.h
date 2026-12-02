// Copyright Epic Games, Inc. All Rights Reserved.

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
	 * Every function below returns NotAVersePathRow when VersePathRow isn't a live Verse path row, NoAccessLevel when it has no access level
	 * (a domain, alias or the root), NotConstructible for Construct on anything but a class or interface, and RegistryNotReady when the
	 * registry isn't registered yet.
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
	 * Sets VersePathRow's access level for Setting and marks it authored. Also returns EpicInternalNotAllowed when NewValue is EpicInternal
	 * and IsEpicInternalAccessAllowed is false.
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
	 * Replaces VersePathRow's Setting grants with GrantPaths and marks the row authored. A path with no row yet gets a placeholder row.
	 * Returns the paths it dropped: ones that don't start with '/', ones whose row isn't a module or domain (such as the root "/"), and
	 * epic_internal scopes when VersePathRow isn't Epic-internal.
	 */
	UE_INTERNAL UE_API TValueOrError<TArray<FString>, UE::UnifiedError::FError> SetVersePathAccessGrants(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting, const TArray<FString>& GrantPaths);

	/**
	 * Swaps one Setting grant on VersePathRow from OldGrantee to NewGrantee. Pass InvalidRowHandle for either side to only add or only
	 * remove. Marks the row authored only when a grant actually changed. Also returns NotAVersePathRow when NewGrantee isn't a live Verse
	 * path row, NotAGrantableScope when it isn't a module or domain, and EpicInternalScopeGrantNotAllowed when it's an epic_internal scope
	 * and VersePathRow isn't Epic-internal.
	 */
	UE_INTERNAL UE_API TValueOrError<void, UE::UnifiedError::FError> ReplaceVersePathAccessGrant(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting, RowHandle OldGrantee, RowHandle NewGrantee);

#if WITH_EDITOR
	/** For editor UI that shows whether a level was set: VersePathRow's own level for Setting, unset where GetVersePathAccess would fall back. */
	UE_INTERNAL UE_API TValueOrError<TOptional<EVerseAccessLevel>, UE::UnifiedError::FError> FindVersePathAccess(
		ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting);
#endif // WITH_EDITOR

#if WITH_AUTOMATION_WORKER
	/** Sets or clears VersePathRow's authored flag without touching its access levels, for tests that stage compiled rows. */
	UE_INTERNAL UE_API void SetVersePathAccessAuthoredForTesting(ICoreProvider& Storage, RowHandle VersePathRow, bool bAuthored);

	/** Removes VersePathRow's access level for Setting, for tests that stage a row with none. */
	UE_INTERNAL UE_API void ClearVersePathAccessForTesting(ICoreProvider& Storage, RowHandle VersePathRow, EVersePathAccessSetting Setting);
#endif // WITH_AUTOMATION_WORKER
} // namespace UE::Editor::DataStorage

#undef UE_API
