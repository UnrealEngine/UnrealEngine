// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
