// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/Handles.h"

namespace verse
{
	class entity;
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
} // namespace UE::InteractiveVisualizers::Entity
