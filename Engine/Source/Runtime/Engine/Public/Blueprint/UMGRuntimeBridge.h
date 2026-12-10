// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Features/IModularFeature.h"

class UGameInstance;
class ULocalPlayer;
class SWidget;

/**
 * Modular-feature bridge that lets the Engine module use the small slice of UMG functionality it
 * needs without a link/include dependency on the UMG module (which would create a circular module
 * reference, since UMG depends on Engine). UMG registers the implementation at module startup; see
 * UMGRuntimeBridge.cpp in both Engine and UMG.
 */
class IUMGRuntimeBridge : public IModularFeature
{
public:
	/** Modular-feature name used to register/look up the bridge. */
	static ENGINE_API const FName FeatureName;

	virtual ~IUMGRuntimeBridge() = default;

	/** Create a UUserWidget of the given class owned by the given game instance, returned as a UObject. */
	virtual UObject* CreateUserWidget(UGameInstance* OwningGameInstance, UClass* UserWidgetClass) = 0;

	/** If the object is a UUserWidget, return its underlying Slate widget; otherwise return null. */
	virtual TSharedPtr<SWidget> TakeWidget(UObject* UserWidgetObject) = 0;

	/**
	 * If ContextObject is a UUserWidget, output its owning local player (which may be null) and
	 * return true. Returns false if ContextObject is not a UUserWidget.
	 */
	virtual bool TryGetOwningLocalPlayerFromUserWidget(const UObject* ContextObject, ULocalPlayer*& OutLocalPlayer) const = 0;
};

/**
 * Returns the registered UMG runtime bridge, loading the UMG module on demand. Returns nullptr if
 * UMG is unavailable (e.g. a target that does not include UMG).
 */
ENGINE_API IUMGRuntimeBridge* GetUMGRuntimeBridge();
