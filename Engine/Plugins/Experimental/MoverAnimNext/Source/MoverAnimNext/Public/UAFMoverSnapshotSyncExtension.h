// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MoverSimulationExtension.h"
#include "UObject/NameTypes.h"

namespace UE::UAF::Mover
{
	// Name the mixer provider registers the extension under on the mover component
	inline const FLazyName SnapshotSyncExtensionName = FLazyName("UAFMoverSnapshotSync");

	// Name the mixer provider registers FUAFMoverSyncStateSyncExtension under on the mover component
	inline const FLazyName SyncStateSyncExtensionName = FLazyName("UAFMoverSyncStateSync");
}

/**
 * Copies the graph snapshots captured during the step into the Mover sync state when UAFMover.SnapshotInSyncState is on,
 * so they replicate and roll back with the frame. With the cvar off, it removes the entry from the sync state so the
 * snapshot never causes a reconcile.
 */
class MOVERANIMNEXT_API FUAFMoverSnapshotSyncExtension : public IMoverSimulationExtension
{
public:
	virtual void OnPostStep(FMoverPostStepContext& Context) const override;
};
