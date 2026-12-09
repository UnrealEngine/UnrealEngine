// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "ChangeTracking/PCGChangeTrackingRegistry.h"
#include "UObject/ObjectKey.h"

class FTransactionObjectEvent;

namespace verse
{
	class entity;
}

/** Translates SceneGraph authoring changes into PCG selection dependency changes. */
class FPCGEntityTracker : public IPCGChangeTracker
{
public:
	virtual ~FPCGEntityTracker() override;

	static TUniquePtr<IPCGChangeTracker> MakeInstance(FPCGTrackingManager* InOwner);
	static FName GetName();

	virtual void Tick() override;
	virtual bool OnObjectPropertyChanged(const UObject* InObject, FPropertyChangedEvent& InEvent) override;

private:
	explicit FPCGEntityTracker(FPCGTrackingManager* InOwner);
	
	struct FPendingEntityChangeKey
	{
		TObjectKey<verse::entity> Entity;
		TObjectKey<UObject> OriginatingObject;
		
		bool operator==(const FPendingEntityChangeKey& Other) const
		{
			return Entity == Other.Entity && OriginatingObject == Other.OriginatingObject;
		}
		
		friend uint32 GetTypeHash(const FPendingEntityChangeKey& Value)
		{
			return HashCombine(GetTypeHash(Value.Entity), GetTypeHash(Value.OriginatingObject));
		}
	};
	
	struct FPendingEntityChangeValue
	{
		TObjectKey<verse::entity> Parent;
	};

	void QueueObjectChange(const UObject* InObject);
	void OnObjectModified(UObject* InObject);
	void OnObjectTransacted(UObject* InObject, const FTransactionObjectEvent& InEvent);

	using FPendingEntityChangeMap = TMap<FPendingEntityChangeKey, FPendingEntityChangeValue>;
	FPendingEntityChangeMap PendingChanges;
};

#endif // WITH_EDITOR
