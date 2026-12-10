// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "ExternalDirtyActorsTracker.h"
#include "GameFramework/Actor.h"
#include "Misc/Guid.h"
#include "Templates/PimplPtr.h"

class FReferenceCollector;
class ULevel;

struct FLevelExternalDirtyActorsTrackerStore
{
	using Type = FGuid;
	using OwnerType = ULevel;

	static FGuid Store(ULevel* InOwner, AActor* InActor) { return InActor->GetActorGuid(); }
};

/**
 * Keeps a level's dirty external actors alive. Deleted ones are otherwise pinned only by the transaction buffer, and
 * resetting it lets the emptied package die before a save can delete its file.
 */
class FLevelExternalDirtyActorsTracker : public TExternalDirtyActorsTracker<FLevelExternalDirtyActorsTrackerStore>
{
public:
	explicit FLevelExternalDirtyActorsTracker(ULevel* InLevel);

	/** Returns null if InLevel does not need tracking. */
	static TPimplPtr<FLevelExternalDirtyActorsTracker> CreateIfNecessary(ULevel* InLevel);

	void AddReferencedObjects(FReferenceCollector& Collector) const;
};

#endif // WITH_EDITOR
