// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtr.h"

#include "CadencePredictsVarsSubsystem.generated.h"

class FCadencePredictsVarStateSource;
class FProperty;
struct FPredictsReceivedField;

/** Client tracking provider for every object Predicts has replicated to this client with <predicts> vars, so the state cache captures them each frame and a rewind restores them. Client only: the server never rewinds, and a server source would be keyframed to clients as a transform. */
UCLASS()
class UCadencePredictsVarsSubsystem : public UWorldSubsystem, public ICadenceTrackingProvider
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

private:
	/** An object Predicts replicated to this client with vars a source can cache, and that source once the cache tracks it. */
	struct FKnownObject
	{
		TWeakObjectPtr<UObject> Object;
		TArray<FProperty*> Vars;

		/** The cache owns the source, so this goes stale when the object is untracked. */
		TWeakPtr<FCadencePredictsVarStateSource> Source;
	};

	/** Client: finds new objects, and a tracked object's received vars go into the cache at the frame they belong to, instead of over the live values. */
	void OnPredictsFieldsReceived(const UObject* WorldContext, UObject& Object, TArrayView<FPredictsReceivedField> Fields, uint64 ServerFrame);

	/** Object's entry, added on first sight if it has cacheable vars, else null. */
	FKnownObject* FindOrAddKnownObject(UObject& Object);

	/** The cache this provider is registered with. */
	TWeakObjectPtr<UCadenceStateCacheSubsystem> RegisteredWith;

	/** Every object that arrived with cacheable vars. Predicts sends all of an object's vars with it, so its first received fields find it. */
	TMap<TObjectKey<UObject>, FKnownObject> KnownObjects;

	FDelegateHandle FieldsReceivedHandle;
};
