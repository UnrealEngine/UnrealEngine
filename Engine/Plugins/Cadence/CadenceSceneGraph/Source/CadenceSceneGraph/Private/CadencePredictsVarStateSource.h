// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Cadence/CadenceStateCacheSubsystem.h"
#include "UObject/WeakObjectPtr.h"

class FProperty;
class UVerseClass;
struct FPredictsReceivedField;

namespace UE::CadenceSceneGraph
{
	/** The <predicts> vars of Class a var source caches: not @predicts_extern, not constants, and of a type it can copy (int, float, logic, enum, object reference, a struct whose members a capture holds are all of such types, or an option of one of those). Built once per class and returned by copy, since the per-class cache can grow while a caller holds the result. */
	TArray<FProperty*> GetCachedPredictsVars(const UVerseClass& Class);

	/** Whether Class has a <predicts> var a var source cannot cache (GetCachedPredictsVars leaves it out for its type): state a rewind does not restore. */
	bool HasUncachedPredictsVars(const UVerseClass& Class);
}

/** Caches a Verse object's <predicts> vars in the state cache's opaque bytes, so a rewind restores them before the replay re-runs the code that writes them. An object reference is cached weakly: a rewind to a capture whose object is gone restores null, and restores an option of that object as unset. A struct is cached as its <predicts> members alone, or, where Predicts replicates it as one native value, as that value's properties. The summary is unused. */
class FCadencePredictsVarStateSource final : public ICadenceStateSource
{
public:
	FCadencePredictsVarStateSource(UObject& InObject, const TArray<FProperty*>& InVars);

	/** Client receive: merges the received values of cached vars into the last known server state and hands it to Cache as the authoritative state at LocalFrame, claiming those fields when Cache takes it; ServerStamp, the payload's own server stamp, dates a state that arrives older than the history (INDEX_NONE falls back to the frame's recorded stamp). */
	bool ConsumeReceivedFields(UCadenceStateCacheSubsystem& Cache, uint64 LocalFrame, TArrayView<FPredictsReceivedField> Fields, int64 ServerStamp = INDEX_NONE);
	/** Client receive before the cache tracks the object (or before a frame maps): the stock write applies the values, and they are the server's values the later compares start from. Whether a field was one of the vars this source records. */
	bool NoteReceivedFieldsUntracked(TArrayView<FPredictsReceivedField> Fields);
	/** Revises captured predicted state in slots after CallFrame from the component's live vars. */
	void ReviseCapturedPlaybackState(UCadenceStateCacheSubsystem& Cache, uint64 CallFrame);
	/** The server's values as far as the payloads carried them, empty before the first: for the cache's last real state when a payload did not land. */
	TConstArrayView<uint8> GetServerVars() const { return ServerState; }

	/** False for a source that stands for its object's drivers alone. */
	bool CachesVars() const { return !Vars.IsEmpty(); }

	//~ Begin ICadenceStateSource interface
	virtual bool ReadState_GameThread(FCadenceBodyState& OutState) const override;
	virtual bool RestoreState_GameThread(const FCadenceBodyState& State) override;
	virtual bool IsValid_GameThread() const override;
	virtual ECadenceStateFields GetComparedFields() const override;
	virtual void SaveOpaqueState_GameThread(TArray<uint8>& OutBytes) const override;
	virtual void LoadOpaqueState_GameThread(TConstArrayView<uint8> Bytes) override;
	virtual bool OpaqueStatesMatch_GameThread(TConstArrayView<uint8> Predicted, TConstArrayView<uint8> Authoritative) const override;
	virtual bool InterpolateOpaqueState_GameThread(TConstArrayView<uint8> Base, TConstArrayView<uint8> Start, TConstArrayView<uint8> End, double Alpha, TArray<uint8>& OutBytes) const override;
	virtual bool CanJudgeAlignedOpaqueState_GameThread() const override { return true; }
	virtual bool HasStateToAlign_GameThread() const override { return !FloatOffsets.IsEmpty(); }
	virtual void LoadOpaqueStateAfterSkip_GameThread(TConstArrayView<uint8> Predicted, TConstArrayView<uint8> Landed) override;
	virtual bool JudgeAlignedOpaqueState_GameThread(TConstArrayView<uint8> Predicted, TConstArrayView<uint8> Aligned, TConstArrayView<uint8> Landed, TConstArrayView<uint8> PreviousLanded, double StepsSincePreviousLanded, double FractionTolerance, FString* OutDifferences) const override;
	virtual bool IsServerStateInFlight_GameThread() const override;
	/** The <predicts> payload carries every change of a var to every client the object is replicated to; until a payload has carried every var the state still holds guesses of the client's, and the source cannot tell. */
	virtual ECadenceServerSends GetServerSends_GameThread() const override;
	virtual void ReadServerState_GameThread(TOptional<FCadenceBodyState>& OutSummary, TArray<uint8>& OutOpaque) const override;
	virtual const APlayerState* GetDrivingPlayer_GameThread() const override;
	virtual void GetDrivingPlayers_GameThread(TArray<const APlayerState*>& OutPlayers) const override;
	virtual const FBodyInstance* FindRecordsPhysicsBodyForVD() const override;
	virtual const UObject* GetRecordsOwnerObjectForVD() const override;
	virtual bool RecordsInputsForVD() const override;
	virtual FString GetDebugName() const override;
	//~ End ICadenceStateSource interface

private:
	/** Whether a payload has carried every var, so ServerState holds no guess of the client's. */
	bool HoldsEveryServerVar() const { return ServerState.Num() == StateSize && ServerKnown.CountSetBits() == Vars.Num(); }

	/** The key the object's drivers are looked up under: the entity a component is on, else what UE::CadenceSceneGraph::GetDriverKey gives. */
	UObject* FindDriverKey() const;
	/** Writes the live object's value of every var no payload has carried into ServerState: there is no server value for them, so they stand as the client has them. */
	void FillUnknownVarsFromLive(const UObject& Live);
	/** "Name=value" for every var whose predicted and authoritative values differ, for the correction log. */
	FString DescribeDifferences(TConstArrayView<uint8> Predicted, TConstArrayView<uint8> Authoritative) const;

	TWeakObjectPtr<UObject> Object;

	/** Owned by the object's class, which outlives every instance it caches vars for. */
	TArray<FProperty*> Vars;

	/** Where each var's value starts in a capture, parallel to Vars. */
	TArray<int32> Offsets;

	/** Bytes one capture takes: the vars' values back to back. */
	int32 StateSize = 0;

	/** Where each float the partial step's handler run integrates sits in a capture, in capture order: a float var's value and every float member of a struct var, never an option's; a source with none is not stepped. */
	TArray<int32> FloatOffsets;

	/** The server's values as of the newest received payload. A payload carries only changed vars, so the rest keep their last received values; a var never received while tracked takes the client's prediction at each landing, there being no server value to judge it against. Empty until the first one. */
	TArray<uint8> ServerState;
	/** Per var, whether any payload has carried it, before or since the cache tracked the object: only those are server state. */
	TBitArray<> ServerKnown;
};
