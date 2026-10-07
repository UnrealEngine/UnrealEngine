// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "ChangeTracking/PCGChangeTrackingRegistry.h"

#include "UObject/ObjectKey.h"

class FPCGTrackingManager;
class UObject;

namespace verse
{
	class entity;
}

namespace PCGEntityTracker
{
	static const FPCGTrackingChangeID EntityChanged(0x53338C8B, 0xE53A4C8A, 0x9AA800BC, 0xE5B669E4);
}

class FPCGEntityTracker : public IPCGChangeTracker
{
public:
	virtual ~FPCGEntityTracker();

	static TUniquePtr<IPCGChangeTracker> MakeInstance(FPCGTrackingManager* InOwner);
	static FName GetName();

	virtual void Tick();
	virtual bool OnObjectPropertyChanged(const UObject* InObject, FPropertyChangedEvent& InEvent) override;

private:
	FPCGEntityTracker(FPCGTrackingManager* InOwner);

	void OnEntityChanged(const verse::entity* InEntity, const FPCGTrackingChangeID& InChangeID, const UObject* InOriginatingChangeObject);

	TMap<TObjectKey<verse::entity>, TTuple<FObjectKey, FPCGTrackingChangeID>> DelayedChangedEntities;
};

#endif // WITH_EDITOR