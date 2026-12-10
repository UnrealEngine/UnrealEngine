// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class FTimerManager;
class UPackage;

class INavigationSystemEditorProvider
{
public:
	virtual ~INavigationSystemEditorProvider() = default;
	virtual FTimerManager* GetEditorTimerManager() const = 0;
	virtual bool AreAnyEditorViewportsVisible() const = 0;
	virtual bool IsNavigationShowFlagSetOnAnyEditorViewport() const = 0;
	virtual void RedrawAllEditorViewports() const = 0;
	virtual void ConfigureNavMeshBoundsActorFactories() const = 0;
	// Attempts to delete Package via source control. Returns true if a source-control delete was attempted and succeeded.
	// Returns false if source control is not enabled (caller should fall back to a direct file delete).
	virtual bool DeletePackageWithSourceControl(UPackage* Package) const = 0;
};

NAVIGATIONSYSTEM_API void SetNavigationSystemEditorProvider(INavigationSystemEditorProvider* Provider);
NAVIGATIONSYSTEM_API INavigationSystemEditorProvider* GetNavigationSystemEditorProvider();

DECLARE_MULTICAST_DELEGATE_TwoParams(FNavSysOnEditorMapOpened, const FString&, bool);
NAVIGATIONSYSTEM_API FNavSysOnEditorMapOpened& NavSysOnEditorMapOpened();
