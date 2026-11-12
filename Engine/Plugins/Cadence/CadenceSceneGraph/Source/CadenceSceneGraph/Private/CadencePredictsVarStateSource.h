// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Cadence/CadenceStateCacheSubsystem.h"
#include "UObject/WeakObjectPtr.h"

class FProperty;
class UVerseClass;
struct FPredictsReceivedField;

namespace UE::CadenceSceneGraph
{
	/** The <predicts> vars of Class a var source caches: not @predicts_extern, not constants, and of a type it can copy (int, float, logic, enum, object reference). Built once per class and returned by copy, since the per-class cache can grow while a caller holds the result. */
	TArray<FProperty*> GetCachedPredictsVars(const UVerseClass& Class);
}

/** Caches a Verse object's <predicts> vars in the state cache's opaque bytes, so a rewind restores them before the replay re-runs the code that writes them. An object reference is cached weakly: a rewind to a capture whose object is gone restores null. The summary is unused. */
class FCadencePredictsVarStateSource final : public ICadenceStateSource
{
public:
	FCadencePredictsVarStateSource(UObject& InObject, const TArray<FProperty*>& InVars);

	/** Client receive: merges the received values of cached vars into the last known server state and hands it to Cache as the authoritative state at LocalFrame, claiming those fields when Cache takes it. */
	bool ConsumeReceivedFields(UCadenceStateCacheSubsystem& Cache, uint64 LocalFrame, TArrayView<FPredictsReceivedField> Fields);

	//~ Begin ICadenceStateSource interface
	virtual bool ReadState_GameThread(FCadenceBodyState& OutState) const override;
	virtual bool RestoreState_GameThread(const FCadenceBodyState& State) override;
	virtual bool IsValid_GameThread() const override;
	virtual ECadenceStateFields GetComparedFields() const override;
	virtual void SaveOpaqueState_GameThread(TArray<uint8>& OutBytes) const override;
	virtual void LoadOpaqueState_GameThread(TConstArrayView<uint8> Bytes) override;
	virtual bool OpaqueStatesMatch_GameThread(TConstArrayView<uint8> Predicted, TConstArrayView<uint8> Authoritative) const override;
	virtual const APlayerState* GetDrivingPlayer_GameThread() const override;
	virtual void GetDrivingPlayers_GameThread(TArray<const APlayerState*>& OutPlayers) const override;
	virtual const FBodyInstance* FindRecordsPhysicsBodyForVD() const override;
	virtual const UObject* GetRecordsOwnerObjectForVD() const override;
	virtual bool RecordsInputsForVD() const override;
	virtual FString GetDebugName() const override;
	//~ End ICadenceStateSource interface

private:
	/** "Name=value" for every var whose predicted and authoritative values differ, for the correction log. */
	FString DescribeDifferences(TConstArrayView<uint8> Predicted, TConstArrayView<uint8> Authoritative) const;

	TWeakObjectPtr<UObject> Object;

	/** Owned by the object's class, which outlives every instance it caches vars for. */
	TArray<FProperty*> Vars;

	/** Where each var's value starts in a capture, parallel to Vars. */
	TArray<int32> Offsets;

	/** Bytes one capture takes: the vars' values back to back. */
	int32 StateSize = 0;

	/** The server's values as of the newest received payload. A payload carries only changed vars, so the rest keep their last received values. Empty until the first one. */
	TArray<uint8> ServerState;
};
