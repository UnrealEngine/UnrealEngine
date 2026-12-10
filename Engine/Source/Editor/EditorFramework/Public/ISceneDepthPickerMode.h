// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"
#include "Math/MathFwd.h"

DECLARE_DELEGATE_OneParam( FOnSceneDepthLocationSelected, FVector );

/**
 * Interface to the scene-depth picking (eyedropper) viewport mode, implemented by the SceneDepthPickerMode module.
 * Lets lower modules (e.g. PropertyEditor) drive depth picking without depending on SceneDepthPickerMode/UnrealEd.
 */
class ISceneDepthPickerMode
{
public:
	virtual ~ISceneDepthPickerMode() = default;

	/**
	 * Enter scene depth picking mode (note: will cancel any current scene depth picking)
	 * @param	InOnSceneDepthLocationSelected	Delegate to call when user has selected a location to sample the scene depth
	 */
	virtual void BeginSceneDepthPickingMode(FOnSceneDepthLocationSelected InOnSceneDepthLocationSelected) = 0;

	/** Exit scene depth picking mode */
	virtual void EndSceneDepthPickingMode() = 0;

	/** @return Whether or not scene depth picking mode is currently active */
	virtual bool IsInSceneDepthPickingMode() const = 0;

	/** Set/Get the active implementation (registered by the SceneDepthPickerMode module on startup). May be null if that module is not loaded. */
	static EDITORFRAMEWORK_API void Set(ISceneDepthPickerMode* InInstance);
	static EDITORFRAMEWORK_API ISceneDepthPickerMode* Get();
};
