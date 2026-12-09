// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetEditorModeManager.h"
#include "Templates/SharedPointer.h"

class FDataflowPreviewSceneBase;
class USelection;
class UTypedElementSelectionSet;

/**
 * Mode manager for a Dataflow preview scene.
 *
 * Forwards selection accessors to the scene-local FDataflowSceneSelection, and
 * severs the SelectNoneEvent hook that FEditorModeTools installs in its own
 * constructor. Without that removal, a "Select None" fired from any other
 * editor would clear the Dataflow selection. Mirrors FChaosVDEditorModeTools.
 */
class FDataflowEditorModeTools : public FAssetEditorModeManager
{
public:
	explicit FDataflowEditorModeTools(const TWeakPtr<FDataflowPreviewSceneBase>& InScenePtr);

	virtual FString GetReferencerName() const override;
	virtual USelection* GetSelectedActors() const override;
	virtual USelection* GetSelectedObjects() const override;
	virtual USelection* GetSelectedComponents() const override;
	virtual UTypedElementSelectionSet* GetEditorSelectionSet() const override;

	TWeakPtr<FDataflowPreviewSceneBase> GetScene() const { return ScenePtr; }

protected:
	TWeakPtr<FDataflowPreviewSceneBase> ScenePtr;
};
