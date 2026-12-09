// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Delegates/IDelegateInstance.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UObject;
class UUserWidget;
class UWidgetBlueprintLiveEditSubsystem;

/**
 * Rebuilds each PIE widget that a widget blueprint compile reinstances in place behind its existing host.
 * The rebuild waits until the compile has replaced references, so Event Construct sees only new objects.
 */
class FWidgetBlueprintLiveEditReinstancer
{
public:
	explicit FWidgetBlueprintLiveEditReinstancer(UWidgetBlueprintLiveEditSubsystem& InSubsystem);
	~FWidgetBlueprintLiveEditReinstancer();

	/** Starts listening for reinstanced objects; does nothing when already listening. */
	void Start();

	/** Stops listening for reinstanced objects and drops the rebuilds still waiting; does nothing when not listening. */
	void Stop();

	bool IsStarted() const;

private:
	/** A replaced PIE widget waiting for its compile to replace references. Weak pointers, which reference replacement never rewrites. */
	struct FPendingRebuild
	{
		/** The widget that still owns the host, the player context and the viewport slot. */
		TWeakObjectPtr<UUserWidget> HostOwner;

		/** The object most recently replaced on the way from HostOwner to Replacement. */
		TWeakObjectPtr<UUserWidget> Replaced;

		TWeakObjectPtr<UUserWidget> Replacement;
	};

	void HandleObjectsReplaced(const TMap<UObject*, UObject*>& OldToNewInstanceMap);
	void HandleObjectsReinstanced(const TMap<UObject*, UObject*>& OldToNewInstanceMap);

	UWidgetBlueprintLiveEditSubsystem& Subsystem;
	TArray<FPendingRebuild> PendingRebuilds;
	FDelegateHandle ObjectsReplacedHandle;
	FDelegateHandle ObjectsReinstancedHandle;
};
