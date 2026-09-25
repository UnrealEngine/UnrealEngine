// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/AssetComponentHelpers.h"

class FDecalAssetComponentEditorUtilities : public FAssetComponentEditorUtilities
{
public:
	virtual FTopLevelAssetPath GetAssetPathFromComponent(TNotNull<const verse::component*> InComponent) const override;
};
