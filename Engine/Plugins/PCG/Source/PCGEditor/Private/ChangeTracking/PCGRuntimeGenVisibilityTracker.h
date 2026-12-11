// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "ChangeTracking/PCGChangeTrackingRegistry.h"

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "RenderingAvailable.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class FPCGTrackingManager;
class IPCGGraphExecutionSource;

/**
 * Hides the managed resources of runtime generated sources in the editor while the actor owning their original source is hidden,
 * or while all the terrain their graph tracks is hidden (see FPCGChangeTrackingRegistry::RegisterTerrainClass).
 * Covers resources that implement UPCGManagedResource::ApplyHiddenInEditor.
 */
class FPCGRuntimeGenVisibilityTracker : public IPCGChangeTracker
{
public:
	static TUniquePtr<IPCGChangeTracker> MakeInstance(FPCGTrackingManager* InOwner);
	static FName GetName();

	virtual ~FPCGRuntimeGenVisibilityTracker() override;

	virtual void Tick() override;
	virtual void OnExecutionSourceGeneratedOrCleaned(IPCGGraphExecutionSource* InExecutionSource) override;

private:
	FPCGRuntimeGenVisibilityTracker(FPCGTrackingManager* InOwner);

	void OnActorEditorVisibilityChanged(TConstArrayView<AActor*> InActors);
	void OnRenderingAvailable();

	static const FLazyName Name;

	/** Generated sources whose visibility is updated on the next tick. */
	TSet<TWeakObjectPtr<UObject>> SourcesToUpdate;
	bool bUpdateAllSources = true;

	/** Show flags of the registered terrain classes that are currently hidden. */
	TArray<int32> HiddenTerrainShowFlags;

	/** Re-applies hidden-in-editor state to proxies once rendering comes up and loaded worlds have created their scenes. */
	UE::RenderCore::FOnRenderingAvailableRegistration RenderingAvailableRegistration;
};

#endif // WITH_EDITOR
