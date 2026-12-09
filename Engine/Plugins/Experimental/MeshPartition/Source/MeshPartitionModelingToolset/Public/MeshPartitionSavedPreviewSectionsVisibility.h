// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Optional.h"
#include "UObject/WeakObjectPtr.h"

namespace UE::MeshPartition
{
class UMeshPartitionEditorComponent;

/**
 * Saved partition-wide preview-section visibility for a show-editing-region-only edit session.
 * Restore resolves through its own weak pointer, so it does not depend on the edit's target modifiers still resolving.
 */
struct FSavedPreviewSectionsVisibility
{
	/** Saves the current visibility and hides all of the partition's preview sections. No-op if a save is already held. */
	void SaveAndHide(UMeshPartitionEditorComponent& InEditorComponent);

	/** Restores the saved visibility (if the editor component still resolves) and clears the saved state. */
	void Restore();

private:
	TOptional<bool> SavedVisible;
	TWeakObjectPtr<UMeshPartitionEditorComponent> EditorComponent;
};
} // namespace UE::MeshPartition
