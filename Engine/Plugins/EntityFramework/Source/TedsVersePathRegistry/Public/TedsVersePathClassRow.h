// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Handles.h"
#include "Experimental/UnifiedError/UnifiedError.h"
#include "Misc/Build.h"
#include "TedsVersePathRegistry.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

#define UE_API TEDSVERSEPATHREGISTRY_API

class ITransactionObjectAnnotation;
class UClass;
class UEntityPrefab;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;

	/**
	 * True when EpicInternal is a legal access level for Class's Verse path row, whether or not that row exists yet. When the row is live
	 * this is IsEpicInternalAccessAllowed on it; otherwise it predicts what CreateVersePathClassRow would tag. Returns InvalidVersePath
	 * when Class has no Verse path and isn't in an Epic-internal plugin.
	 */
	UE_INTERNAL UE_API TValueOrError<bool, UE::UnifiedError::FError> IsEpicInternalAccessAllowedForClass(ICoreProvider& Storage, const UClass& Class);

	/** The access CreateVersePathClassRow sets on a class row. */
	struct FVersePathClassRowParams
	{
		EVerseAccessLevel ReadAccess = EVerseAccessLevel::Public;
		EVerseAccessLevel ConstructorAccess = EVerseAccessLevel::Internal;

		// Set when the levels above came from an asset's persisted policy rather than these defaults.
		bool bAuthored = false;

		// Scope module paths granted read access; only meaningful when ReadAccess is Scoped.
		TArray<FString> ReadGrantPaths;

		// Scope module paths granted construct access; only meaningful when ConstructorAccess is Scoped.
		TArray<FString> ConstructGrantPaths;
	};

	/**
	 * Finds or creates the Verse path row for Class and sets Params on it. Returns a row owned by a Verse compile untouched and promotes a
	 * placeholder row. Returns VersePathOccupied when the path is taken by another kind of row, NotAClassRow when the row there can't
	 * hold class access, InvalidVersePath when Class has no Verse path, or RegistryNotReady. Grant paths that can't be applied are logged,
	 * since the row is still set. Also syncs a prefab's member rows, except on a compile-owned row. Game thread only.
	 */
	UE_INTERNAL UE_API TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> CreateVersePathClassRow(
		ICoreProvider& Storage, const UClass& Class, const FVersePathClassRowParams& Params = {});

	/**
	 * Makes the member rows under Class's row match the prefab CDO's OwnedEntities and Components, as a Verse compile would: missing rows
	 * are added with Internal read access and stale ones removed. Rows a Verse compile owns are kept. Does nothing when Class has no row,
	 * isn't a prefab or has no CDO. Returns InvalidVersePath when Class has no Verse path, or RegistryNotReady. Game thread only.
	 */
	UE_INTERNAL UE_API TValueOrError<void, UE::UnifiedError::FError> SyncVersePathClassMemberRows(ICoreProvider& Storage, const UClass& Class);

	/**
	 * Moves the row registered at OldVersePath to Class's current Verse path and updates its name, parents and Epic-internal state, keeping
	 * its access. Descendant rows move with it; one whose new path is taken loses its old registration instead of replacing the occupant.
	 * Empty when no live row is registered at OldVersePath. Returns NotAClassRow when that row isn't a class row, VersePathOccupied when
	 * another live row has the new path, InvalidVersePath when Class has no Verse path, or RegistryNotReady. Game thread only.
	 */
	UE_INTERNAL UE_API TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> RenameVersePathClassRow(
		ICoreProvider& Storage, FStringView OldVersePath, const UClass& Class);

	/**
	 * Removes the class row at VersePath and its registration. Descendant rows are removed with it. Does nothing when no live row is
	 * registered there, or when the row is owned by a Verse compile. Returns NotAClassRow when the row there isn't a class row, or
	 * RegistryNotReady. Game thread only.
	 */
	UE_INTERNAL UE_API TValueOrError<void, UE::UnifiedError::FError> RemoveVersePathClassRow(ICoreProvider& Storage, FStringView VersePath);

#if WITH_EDITOR
	/**
	 * Undo support for a prefab class's access, which lives in TEDS where transactions don't record it. Only the prefab's undo hooks can
	 * call this, so nothing else can capture or put back the raw access state.
	 */
	class FVersePathClassTransactionAccess
	{
		friend class ::UEntityPrefab;

		/** Return this from FactoryTransactionAnnotation, with a null Class for the default instance, and pass it back from PostEditUndo. */
		UE_INTERNAL static UE_API TSharedPtr<ITransactionObjectAnnotation> MakeClassAccessAnnotation(const UClass* Class);

		/** Puts Class's access back to the state Annotation captured. Annotation must come from MakeClassAccessAnnotation. */
		UE_INTERNAL static UE_API void RestoreClassAccessAnnotation(const UClass& Class, const ITransactionObjectAnnotation& Annotation);
	};
#endif // WITH_EDITOR
} // namespace UE::Editor::DataStorage

#undef UE_API
