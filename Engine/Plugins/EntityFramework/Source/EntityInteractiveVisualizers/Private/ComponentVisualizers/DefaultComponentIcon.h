// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Templates/Function.h"

namespace verse
{
	class entity;
	class transform_component;
}

namespace UE::InteractiveVisualizers::Entity
{
	/**
	 * A transform component gets the default icon while nothing sharing its transform is visible in the editor.
	 * It is shared by the components of its entity and of the descendants that have no transform component of their own.
	 */
	void StartupDefaultComponentIcons();
	void ShutdownDefaultComponentIcons();

	/** Requests a new look at the transform Entity uses, on the next tick. Game thread only. */
	void MarkDefaultComponentIconDirty(const verse::entity* Entity);
	void MarkDefaultComponentIconDirtyForRow(UE::Editor::DataStorage::RowHandle EntityRow);

	/** Visits Transform's entity, then the descendants using Transform, until Visitor returns false. */
	void ForEachEntitySharingTransform(const verse::transform_component& Transform, TFunctionRef<bool(const verse::entity&)> Visitor);

	/** The first entity sharing Transform that is visible in the editor: what a click on its default icon selects. */
	const verse::entity* FindVisibleEntitySharingTransform(const verse::transform_component& Transform);
} // namespace UE::InteractiveVisualizers::Entity
