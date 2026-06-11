// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetEditorViewportLayout.h"

#include "CoreMinimal.h"

class FEntityPrefabViewportLayout : public FAssetEditorViewportLayout
{
public:
	FEntityPrefabViewportLayout();
	virtual ~FEntityPrefabViewportLayout() = default;

	TSharedRef<SWidget> FactoryViewport(FName InTypeName, const FAssetEditorViewportConstructionArgs& ConstructionArgs) override;

	void LoadConfig(const FString& LayoutString) override;
	void SaveConfig(const FString& LayoutString) const override;

	virtual void InvalidateViewports() override;
};
