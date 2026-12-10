// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Iris/ReplicationSystem/NetObjectFactory.h"
#include "Iris/Core/NetObjectReference.h"
#include "Containers/Map.h"

#include "ReplicatedTestObjectFactory.generated.h"

namespace UE::Net
{

class FReplicationTestCreationHeader : public FNetObjectCreationHeader
{
public:
	FString ArchetypeOrStableName;
	FNetObjectReference DynamicObjectOuterReference;
	uint32 NumComponentsToSpawn = 0;
	uint32 NumIrisComponentsToSpawn = 0;
	uint32 NumDynamicComponentsToSpawn = 0;
	uint32 NumConnectionFilteredComponentsToSpawn = 0;
	uint32 NumObjectReferenceComponentsToSpawn = 0;

	bool bForceFailCreateRemoteInstance = false;
	bool bIsStable = false;

	/** Carries UTestReplicatedObjectWithCallbackOrder::bAlwaysNetInitSubObjectsBeforeRoot to the client, where the factory turns it into a creation flag. */
	bool bAlwaysNetInitSubObjectsBeforeRoot = false;

	/** Carries UReplicatedTestObject::bDisableMarkAsGarbage to the client, where the factory turns it into a creation flag. */
	bool bDisableMarkAsGarbage = false;

	virtual FString ToString() const override;

	bool Serialize(const FCreationHeaderContext& Context) const;
	bool Deserialize(const FCreationHeaderContext& Context);
};

} // end namespace UE::Net

UCLASS()
class UReplicatedTestObjectFactory : public UNetObjectFactory
{
	GENERATED_BODY()

public:

	static FName GetFactoryName();

	virtual FInstantiateResult InstantiateReplicatedObjectFromHeader(const FInstantiateContext& Context, const UE::Net::FNetObjectCreationHeader* InHeader) override;

	// UNetObjectFactory interface
	virtual void PostInit(const FPostInitContext& Context) override;

	virtual void DetachedFromReplication(const FDetachContext& Context, const TOptional<FSubObjectDetachContext>& SubObjectContext) override;

	virtual TOptional<FWorldInfoData> GetWorldInfo(const FWorldInfoContext& Context) const override;

	virtual void SubObjectCreatedFromReplication(UE::Net::FNetRefHandle RootObject, UE::Net::FNetRefHandle SubObjectCreated) override;

	virtual void PostInitSubObjects(const FPostInitSubObjectsContext& Context) override;

	virtual void SubObjectDetachedFromReplication(const FDetachContext& Context, const FSubObjectDetachContext& SubObjectContext) override;

	virtual void FillRootObjectReplicationParams(const UE::Net::FRootObjectReplicationParamsContext& Context, UE::Net::FRootObjectReplicationParams& OutParams);

	//------------------------------------------------------------------------

	void SetCreatedObjectsOnNode(TArray<TStrongObjectPtr<UObject>>* InCreatedObjectsOnNode)
	{
		CreatedObjectsOnNode = InCreatedObjectsOnNode;
	}

	//------------------------------------------------------------------------

	void SetWorldUpdateFunctor(TFunction<void(UE::Net::FNetRefHandle, const UObject*, FVector&, float&)> LocUpdateFunctor)
	{
		GetInstanceWorldObjectInfoFunction = LocUpdateFunctor;
	}

	/** Store instance specific replication params. This factory doesn't support any other interface for retrieving the info through other means. */
	void AddRootObjectReplicationParams(const UObject*, const UE::Net::FRootObjectReplicationParams& Params);

public:
	//------------------------------------------------------------------------

	/** Opt in to recording PostInitSubObjectsCalls. Off by default so tests that don't inspect the callback pay nothing for it. */
	void SetRecordPostInitSubObjectsCalls(bool bEnable)
	{
		bRecordPostInitSubObjectsCalls = bEnable;
	}

	/** A single PostInitSubObjects callback. Per subobject state is snapshotted by the instance itself. */
	struct FPostInitSubObjectsCall
	{
		UE::Net::FNetRefHandle RootObjectHandle;
		FWeakObjectPtr RootObjectInstance;

		TArray<UE::Net::FNetRefHandle> SubObjectHandles;
		TArray<FWeakObjectPtr> SubObjectInstances;
	};

	/** Every PostInitSubObjects callback this factory received, in call order. Only recorded after SetRecordPostInitSubObjectsCalls. */
	TArray<FPostInitSubObjectsCall> PostInitSubObjectsCalls;

	/** Hands out the order stamps UTestReplicatedObjectWithCallbackOrder records, so a root object and its subobjects share one sequence. */
	int32 CallbackOrderCounter = 0;

protected:

	virtual TUniquePtr<UE::Net::FNetObjectCreationHeader> CreateAndFillHeader(UE::Net::FNetRefHandle Handle) override;
	
	virtual bool SerializeHeader(const UE::Net::FCreationHeaderContext& Context, const UE::Net::FNetObjectCreationHeader* Header) override;

	virtual TUniquePtr<UE::Net::FNetObjectCreationHeader> CreateAndDeserializeHeader(const UE::Net::FCreationHeaderContext& Context) override;

private:

	TArray<TStrongObjectPtr<UObject>>* CreatedObjectsOnNode = nullptr;
	
	TFunction<void(UE::Net::FNetRefHandle, const UObject*, FVector&, float&)> GetInstanceWorldObjectInfoFunction;

	bool bRecordPostInitSubObjectsCalls = false;

private:
	// Helper for the cases where we actually provide instance specific replication parameters. This is far from ideal but good enough for testing purposes.
	TSparseMap<FWeakObjectPtr, UE::Net::FRootObjectReplicationParams, FDefaultSparseSetAllocator, TWeakObjectPtrMapKeyFuncs<FWeakObjectPtr, UE::Net::FRootObjectReplicationParams>> InstanceReplicationParams;
};
