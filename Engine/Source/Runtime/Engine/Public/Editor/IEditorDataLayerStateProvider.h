// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#if WITH_EDITOR

#include "Containers/ContainersFwd.h"

class UDataLayerInstance;

/**
 * Editor-side data layer state operations (visibility / loaded-in-editor) callable from runtime
 * modules, forwarding to UDataLayerEditorSubsystem. Implemented and registered by the
 * DataLayerEditor module; the getter returns null when that module is not loaded.
 */
class IEditorDataLayerStateProvider
{
public:
	virtual ~IEditorDataLayerStateProvider() = default;

	/** UDataLayerEditorSubsystem::SetDataLayerVisibility. */
	virtual void SetDataLayerVisibility(UDataLayerInstance* DataLayer, bool bIsVisible) = 0;

	/** UDataLayerEditorSubsystem::SetDataLayersVisibility. */
	virtual void SetDataLayersVisibility(const TArray<UDataLayerInstance*>& DataLayers, bool bIsVisible) = 0;

	/** UDataLayerEditorSubsystem::SetDataLayersIsLoadedInEditor. */
	virtual bool SetDataLayersIsLoadedInEditor(const TArray<UDataLayerInstance*>& DataLayers, bool bIsLoadedInEditor, bool bIsFromUserChange) = 0;
};

ENGINE_API void SetEditorDataLayerStateProvider(IEditorDataLayerStateProvider* InProvider);
ENGINE_API IEditorDataLayerStateProvider* GetEditorDataLayerStateProvider();

#endif // WITH_EDITOR
