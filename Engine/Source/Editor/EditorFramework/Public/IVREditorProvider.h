// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

class FLevelEditorViewportClient;

/**
 * Narrow interface that lets editor code query/drive the VR editor without taking a hard
 * dependency on the VREditor module (which depends back on UnrealEd, forming a cycle).
 * The VREditor module registers an implementation on startup via SetVREditorProvider.
 */
class IVREditorProvider
{
public:
	virtual ~IVREditorProvider() = default;

	virtual bool IsVREditorModeActive() = 0;
	virtual bool IsVREditorEnabled() = 0;

	/** True if a VR editor mode instance is currently active (GetVRModeBase() != nullptr). */
	virtual bool HasActiveVRMode() = 0;

	virtual void EnableVREditor(bool bEnable) = 0;

	/** Handles the level editor viewport's SetVREditView: binds/unbinds the place-preview-actor handler on the active VR mode. */
	virtual void HandleSetVREditView(FLevelEditorViewportClient* ViewportClient, bool bGameViewEnable) = 0;
};

/** Registers (or clears, with nullptr) the active VR editor provider. Called by the VREditor module. */
EDITORFRAMEWORK_API void SetVREditorProvider(IVREditorProvider* InProvider);

/** Returns the registered VR editor provider, or nullptr if the VREditor module is not loaded. */
EDITORFRAMEWORK_API IVREditorProvider* GetVREditorProvider();
