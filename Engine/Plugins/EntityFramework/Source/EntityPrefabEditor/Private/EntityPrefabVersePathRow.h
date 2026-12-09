// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "TedsVersePathClassRow.h"

class UEntityPrefab;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::EntityPrefabEditor
{
	/**
	 * Builds class row params from Prefab's persisted ReadAccess / ConstructAccess. Any axis that isn't
	 * set is derived from the package's Asset State the way the digest's legacy output was. bAuthored
	 * is true when at least one axis is set.
	 */
	[[nodiscard]] UE::Editor::DataStorage::FVersePathClassRowParams MakeParamsForPrefab(const UEntityPrefab& Prefab);

	/**
	 * Returns the row mapped at Prefab's generated class Verse path, creating a class row only when the
	 * path has no row at all. That happens when the project loaded with a failed Verse compile and the
	 * prefab only exists on disk: cooked content restores its rows from serialized registry payloads,
	 * but an uncooked prefab's row otherwise comes only from a successful compile, and without one its
	 * access specifiers are uneditable. The new row takes the prefab's persisted ReadAccess /
	 * ConstructAccess, and any axis nobody has set is derived from the package flags.
	 *
	 * An existing row of any kind is returned untouched: CreateVersePathClassRow re-applies params to
	 * any class row a compile hasn't adopted, which would discard unsaved access edits.
	 *
	 * Returns InvalidRowHandle when the prefab has no generated class or the class has no Verse path.
	 * Game thread only.
	 */
	[[nodiscard]] UE::Editor::DataStorage::RowHandle FindOrCreateVersePathRow(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		const UEntityPrefab& Prefab);

	/** Logs the error, if any, of a class row call made for Prefab. Only a path collision is a warning; the rest are expected while assets load. */
	void LogVersePathClassRowFailure(const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError>& Result, const UEntityPrefab& Prefab);
	void LogVersePathClassRowFailure(const TValueOrError<void, UE::UnifiedError::FError>& Result, const UEntityPrefab& Prefab);
}
