// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Components/AssetComponentHelpers.h"

class FParticleSystemAssetComponentEditorUtilities : public FAssetComponentEditorUtilities
{
public:
	FParticleSystemAssetComponentEditorUtilities();
	~FParticleSystemAssetComponentEditorUtilities();

	virtual FTopLevelAssetPath GetAssetPathFromComponent(TNotNull<const verse::component*> InComponent) const override;
	virtual bool ShouldDisplayThumbnail() const override { return true; }
	virtual FName GetAssetPropertyName() const override;

private:
	void OnPostEngineInit();
	void OnExecParticleInvoked(const TCHAR* Str);
};
