// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Cadence/CadenceStateCacheSubsystem.h"
#include "PlaybackPresentation.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtr.h"

#include "CadencePredictsVarsSubsystem.generated.h"

class FCadencePredictsVarStateSource;
class UCadenceSubsystem;
class FProperty;
struct FPredictsReceivedField;

/**
 * Client tracking provider for every object Predicts has replicated to this client with <predicts> vars, so the state cache captures them each frame and a rewind restores them.
 * Also implements IPlaybackPrediction so sound_component and particle_system_component can query Cadence without Component depending on Cadence.
 */
UCLASS()
class UCadencePredictsVarsSubsystem : public UWorldSubsystem, public ICadenceTrackingProvider, public UE::SceneGraphPlayback::IPlaybackPrediction
{
	GENERATED_BODY()

public:
	//~ Begin UWorldSubsystem interface
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End UWorldSubsystem interface

	//~ Begin ICadenceTrackingProvider interface
	virtual void GatherTracked_GameThread(UWorld& World, TArray<FCadenceTrackedCandidate>& OutCandidates) override;
	//~ End ICadenceTrackingProvider interface

	//~ Begin UE::SceneGraphPlayback::IPlaybackPrediction interface
	virtual bool IsServerRunning() const override;
	virtual bool IsRunning() const override;
	virtual bool IsAligningServerState() const override;
	virtual uint64 GetFrame() const override;
	virtual uint64 GetOldestHistoryFrame() const override;
	virtual bool MapServerFrameToLocal(uint64 ServerFrame, uint64& OutLocalFrame) const override;
	virtual void ReviseCapturedPlaybackState(const UObject& Component, uint64 CallFrame) override;
	//~ End UE::SceneGraphPlayback::IPlaybackPrediction interface

private:
	/** Client: finds new objects, and a tracked object's received vars go into the cache at the frame they belong to, instead of over the live values. */
	void OnPredictsFieldsReceived(const UObject* WorldContext, UObject& Object, TArrayView<FPredictsReceivedField> Fields, uint64 ServerFrame);

	TSharedPtr<FCadencePredictsVarStateSource> FindOrAddSource(UObject& Object);

	void HandleFrameSettled() const;
	/** Settles predicted playback on frames Cadence did not drive while the server still runs Cadence. */
	void HandleWorldPostActorTick(UWorld* World, ELevelTick TickType, float DeltaSeconds);

	TWeakObjectPtr<UCadenceStateCacheSubsystem> RegisteredWith;

	/** Retains received server values before the state cache registers the source. */
	using FSourcesByObject = TMap<TObjectKey<UObject>, TSharedRef<FCadencePredictsVarStateSource>>;
	FSourcesByObject SourcesByObject;
	int32 NextPruneSize = 0;

	FDelegateHandle FieldsReceivedHandle;

	TWeakObjectPtr<UCadenceSubsystem> Cadence;
	FDelegateHandle FrameSettledHandle;
	FDelegateHandle WorldPostActorTickHandle;
};
