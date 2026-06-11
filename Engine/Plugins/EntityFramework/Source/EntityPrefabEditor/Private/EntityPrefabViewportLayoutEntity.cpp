// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefabViewportLayoutEntity.h"

#include "SEntityPrefabViewport.h"

FEntityPrefabViewportLayoutEntity::FEntityPrefabViewportLayoutEntity(TSharedPtr<SAssetEditorViewport> InEntityViewport)
	: EntityViewport(StaticCastSharedRef<SEntityPrefabViewport>(InEntityViewport.ToSharedRef()))
{
	InEntityViewport->SetTag("EntityPrefabViewport");
}

TSharedRef<SWidget> FEntityPrefabViewportLayoutEntity::AsWidget() const
{
	return EntityViewport;
}

void FEntityPrefabViewportLayoutEntity::SetKeyboardFocus()
{
	EntityViewport->SetKeyboardFocusToThisViewport();
}

void FEntityPrefabViewportLayoutEntity::OnLayoutDestroyed()
{
	// No cleanup needed:
	// - No PIE session to stop
	// - PreviewScene is owned by the toolkit, not the viewport
	// - ViewportClient cleanup handled by shared pointer ref counting
	// - DropHandler cleaned up by SEntityPrefabViewport's destructor
}

void FEntityPrefabViewportLayoutEntity::SaveConfig(const FString& ConfigSection)
{
	// Nothing defined to be saved
}

FName FEntityPrefabViewportLayoutEntity::GetType() const
{
	static FName DefaultName("Default");
	return DefaultName;
}

void FEntityPrefabViewportLayoutEntity::TakeHighResScreenShot() const
{
	// To be implemented if required
}
