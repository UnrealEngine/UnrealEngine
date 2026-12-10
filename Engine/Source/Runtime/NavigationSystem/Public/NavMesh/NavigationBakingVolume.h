// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/ObjectMacros.h"
#include "GameFramework/Volume.h"
#include "AI/Navigation/NavAgentSelector.h"
#include "NavigationBakingVolume.generated.h"

/**
 * Experimental: editor-only volume marking a region a navigation build should cover, while that build is restricted
 * to active tiles. A bounded rebuild drops navigation outside the volumes, and saving the level makes that permanent.
 * Its tiles ship with the map, but keeping them there needs bPreserveTilesOutsideInvokerRadius.
 */
UCLASS(Experimental, MinimalAPI)
class ANavigationBakingVolume : public AVolume
{
	GENERATED_UCLASS_BODY()

	/** Only agents selected here contribute this volume's tiles to FRecastNavMeshGenerator::BakingVolumeTileSet. An
	 *  agent no volume selects gets an empty set, so no volume bounds its build. */
	UPROPERTY(EditAnywhere, Category = Navigation)
	FNavAgentSelector SupportedAgents;

	//~ Begin AActor Interface
	// Read only while building navigation, so the volume is never needed at runtime.
	virtual bool IsEditorOnly() const override { return true; }

	NAVIGATIONSYSTEM_API virtual void PostRegisterAllComponents() override;
	NAVIGATIONSYSTEM_API virtual void PostUnregisterAllComponents() override;
#if WITH_EDITOR
	NAVIGATIONSYSTEM_API virtual void PostEditMove(bool bFinished) override;
#endif // WITH_EDITOR
	//~ End AActor Interface

#if WITH_EDITOR
	//~ Begin UObject Interface
	NAVIGATIONSYSTEM_API virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
	NAVIGATIONSYSTEM_API virtual void PostEditUndo() override;
	//~ End UObject Interface

	/** Drop any queued refresh so a pending tick cannot fire after the module unloads. Called from ShutdownModule. */
	static NAVIGATIONSYSTEM_API void CancelPendingNavigationRefresh();
#endif // WITH_EDITOR

private:
#if WITH_EDITOR
	/** Queue a re-read of the baking volumes on the next tick, so loading a map costs one refresh, not one per volume. */
	void RequestNavigationRefresh() const;
#endif // WITH_EDITOR
};
