// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/AssetComponentHelpers.h"

class FMeshAssetComponentEditorUtilities : public FAssetComponentEditorUtilities
{
public:
	virtual FTopLevelAssetPath GetAssetPathFromComponent(TNotNull<const verse::component*> InComponent) const override;
	virtual UObject* GetAssetObjectFromComponent(TNotNull<const verse::component*> InComponent) const override;
	virtual bool ShouldDisplayThumbnail() const override { return true; }
	virtual FName GetAssetPropertyName() const override;
};