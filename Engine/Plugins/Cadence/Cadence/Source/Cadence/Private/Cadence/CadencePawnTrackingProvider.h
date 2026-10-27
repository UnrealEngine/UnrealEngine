// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Containers/Set.h"
#include "UObject/WeakObjectPtr.h"

class APawn;
class UCadenceSubsystem;

/** Tracks every player's pawn that Cadence predicts and Chaos does not simulate, derived from GameState->PlayerArray so server and clients offer the same set. */
class FCadencePawnTrackingProvider : public ICadenceTrackingProvider
{
public:
	virtual void GatherTracked_GameThread(UWorld& World, TArray<FCadenceTrackedCandidate>& OutCandidates) override;

private:
	bool IsCandidate(const APawn& Pawn, const UCadenceSubsystem& Cadence);

	TSet<TWeakObjectPtr<const APawn>> WarnedCharacterPawns;
};
