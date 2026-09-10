// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionSavedPreviewSectionsVisibility.h"

#include "MeshPartitionEditorComponent.h"

namespace UE::MeshPartition
{
void FSavedPreviewSectionsVisibility::SaveAndHide(UMeshPartitionEditorComponent& InEditorComponent)
{
	if (SavedVisible.IsSet())
	{
		return;
	}

	SavedVisible = InEditorComponent.ArePreviewSectionsVisible();
	EditorComponent = &InEditorComponent;
	InEditorComponent.SetPreviewSectionsVisibility(false);
}

void FSavedPreviewSectionsVisibility::Restore()
{
	if (!SavedVisible.IsSet())
	{
		return;
	}

	if (UMeshPartitionEditorComponent* const ResolvedEditorComponent = EditorComponent.Get())
	{
		ResolvedEditorComponent->SetPreviewSectionsVisibility(SavedVisible.GetValue());
	}
	SavedVisible.Reset();
	EditorComponent.Reset();
}
} // namespace UE::MeshPartition
