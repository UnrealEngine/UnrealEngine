// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetEditorViewportLayout.h"

#include "CoreMinimal.h"

class SAssetEditorViewport;
class SEntityPrefabViewport;

class FEntityPrefabViewportLayoutEntity : public IEditorViewportLayoutEntity
{
public:
	FEntityPrefabViewportLayoutEntity(TSharedPtr<SAssetEditorViewport> InEntityViewport);

	TSharedRef<SEntityPrefabViewport> AsEntityPrefabViewport() const
	{
		return EntityViewport;
	}

	// IEditorViewportLayoutEntity
	virtual TSharedRef<SWidget> AsWidget() const override;
	virtual void SetKeyboardFocus() override;
	virtual void OnLayoutDestroyed() override;
	virtual void SaveConfig(const FString& ConfigSection) override;
	virtual FName GetType() const override;
	virtual void TakeHighResScreenShot() const override;

protected:
	/** This entity's viewport */
	TSharedRef<SEntityPrefabViewport> EntityViewport;
};