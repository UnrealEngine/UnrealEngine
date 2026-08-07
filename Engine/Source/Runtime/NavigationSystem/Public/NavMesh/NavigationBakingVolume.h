// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/ObjectMacros.h"
#include "GameFramework/Volume.h"
#include "AI/Navigation/NavAgentSelector.h"
#include "NavigationBakingVolume.generated.h"

/**
 * Experimental: editor-only volume marking zones to build when generating only around invokers, which alone
 * builds nothing in the editor. Its tiles ship with the map, but need bPreserveTilesOutsideInvokerRadius at runtime.
 */
UCLASS(Experimental, MinimalAPI)
class ANavigationBakingVolume : public AVolume
{
	GENERATED_UCLASS_BODY()

	/** Experimental navigation baking volumes: agents whose navigation is built inside this volume. */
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
