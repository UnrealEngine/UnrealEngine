// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtrTemplates.h"

class IToolkitHost;
class FAssetEditorToolkit;
class UObject;

/**
 * Opens the "Property Matrix" editor (FPropertyEditorToolkit, an FAssetEditorToolkit) for the given objects.
 * This lives in its own module so the lower-level PropertyEditor module need not inherit UnrealEd's
 * FAssetEditorToolkit. Returns the created toolkit.
 */
namespace PropertyEditorToolkitUtils
{
	PROPERTYEDITORTOOLKIT_API TSharedRef<FAssetEditorToolkit> CreatePropertyEditorToolkit(const TSharedPtr<IToolkitHost>& InitToolkitHost, UObject* ObjectToEdit);
	PROPERTYEDITORTOOLKIT_API TSharedRef<FAssetEditorToolkit> CreatePropertyEditorToolkit(const TSharedPtr<IToolkitHost>& InitToolkitHost, const TArray<UObject*>& ObjectsToEdit);
	PROPERTYEDITORTOOLKIT_API TSharedRef<FAssetEditorToolkit> CreatePropertyEditorToolkit(const TSharedPtr<IToolkitHost>& InitToolkitHost, const TArray<TWeakObjectPtr<UObject>>& ObjectsToEdit);
}
