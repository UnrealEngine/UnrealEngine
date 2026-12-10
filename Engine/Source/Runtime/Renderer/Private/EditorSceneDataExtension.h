// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SceneExtensions.h"
#include "ScenePrimitiveDataEngine.h"

#if WITH_EDITOR

class FPrimitiveSceneInfo;

/**
 * Owner of editor-only scene data. Currently per-primitive selection state (selected in the editor,
 * or wants editor effects), indexed by persistent primitive ID.
 */
class FEditorSceneDataExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FEditorSceneDataExtension);

public:
	FEditorSceneDataExtension(FScene& InScene);

	static bool ShouldCreateExtension(FScene& InScene);
	virtual ISceneExtensionUpdater* CreateUpdater() override;

	void UpdatePrimitiveSelectedState(const FPrimitiveSceneInfo* PrimitiveSceneInfo, bool bIsSelected);

	bool IsPrimitiveSelected(SceneData::FPrimitiveId ScenePrimitiveId) const
	{
		return PrimitivesSelected[ScenePrimitiveId];
	}

	FScenePrimitiveData::TDataArrayDirect<bool> PrimitivesSelected;

private:
	friend class FEditorSceneDataExtensionUpdater;
};

#endif // WITH_EDITOR
