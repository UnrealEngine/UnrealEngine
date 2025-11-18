// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/WeakObjectPtr.h"
#include "Misc/NotNull.h"

class UWorld;
class ULevel;

namespace UE::Net
{

struct FRootObjectSettings
{
	/** Set this true so the object will be relevant to everyone. */
	bool bIsAlwaysRelevant = false;

	/** Set this true when you don't want the root object to be relevant to anyone by default. Useful when you want to make the object relevant only via another root object. */
	bool bIsNotRouted = false;

	/** When set to true, the object will be registered/unregistered in the ReplicationSystem when it has an active dependency to another object. Use this to reduce the amount of objects handled by the replication system if the object is not always active.  */
	bool bOnlyReplicateWhenLinked = false;

	//TODO: Add bRelevantForOwner support

	/** Optional name used when the object is handled by a factory different from the NetRootObjectFactory */
	FName FactoryName;
};


/**
 * Class that is added by composition to any UObject that wants to be a replicated root object
 * The expectation if for the UObject class to:
 * 1) Initialize the adapter early via InitAdapter()
 * 2) Configure the replication settings via Configure() prior to starting replication
 * 3) Provide the ULevel the UObject is a part of
 * 4) Make the object replicated via StartReplication or RelevantWith
 */
class FNetRootObjectAdapter
{
public:

	FNetRootObjectAdapter() = default;
	ENGINE_API FNetRootObjectAdapter(const FRootObjectSettings& Settings);

	/** Initialize the adapter with the object it will be responsible to replicate */
	ENGINE_API void InitAdapter(UObject* ReplicatedObject);

	/** Deinitialize the adapter and clear references */
	ENGINE_API void DeinitAdapter();

	/** 
	 * Configure how the object will be replicated. @See FRootObjectSettings for available options. 
	 * The default behavior is the object will be Always Relevant.
	 */
	ENGINE_API void Configure(const FRootObjectSettings& Settings);

	/** 
	 * Every object needs to be assigned to a ULevel to know which UWorld->ReplicationSystem it will be added to. 
	 * The level will also be used to set level filtering logic to replicate the object only to clients that loaded the level locally.
	 * This must be called early if your object will be replicated conditionnally via RelevantWith
	 * Note: if you don't have a specific level you can use the World->PersistentLevel.
	 */
	ENGINE_API void SetAttachedLevel(ULevel* Level);

	/** 
	 * Start replicating the object.
	 * @param Level: Level the object is a part of. Can be set to null if SetAttachedLevel was previously set.
	 */
	ENGINE_API void StartReplication(ULevel* Level);

	/** Stop replicating the object. */
	ENGINE_API void StopReplication();

	/**
	 * Start replicating the object but make it relevant only via another root object.
	 * You can have relevancy links to multiple different objects. As long as of those is relevant to a client then this object will be too.
	 * @OtherRootObject:  A replicated root object we want to be tie our relevancy status to.
	 */
	ENGINE_API void RelevantWith(const UObject* OtherRootObject);

	/**
	 * Remove the relevancy dependency between our object and another root object
	 * @OtherRootObject: A replicated root object that was previously in a RelevantWith call.
	 */
	ENGINE_API void RemoveRelevantWith(const UObject* OtherRootObject);

	/** The netobject factory to use with this rootobject. By default it will use the UNetRootObjectFactory. */
	ENGINE_API FName GetNetFactoryName() const;

	/** Set to use a netobject factory different from the default. Must be set before replication starts. */
	ENGINE_API void SetNetFactoryName(FName InFactoryName);

	// Status / Config getters

	bool IsInitialized() const
	{
		return bIsInitialized;
	}

	/** Server only: tells if the object was added to the replication system or not */
	bool IsReplicating() const
	{
		return bIsReplicating;
	}

	/** Server only: tells if the object is already attached to a level or not */
	bool HasAttachedLevel() const
	{
		return WeakLevel.IsValid();
	}

	bool IsAlwaysRelevant() const
	{
		return bIsAlwaysRelevant;
	}

	bool IsNotRouted() const
	{
		return bIsNotRouted;
	}

private:

	FName ExplicitNetFactoryName;	

	FWeakObjectPtr WeakReplicatedObject;
	TWeakObjectPtr<ULevel> WeakLevel;

	/** Number of objects we are dependent with. */
	uint32 DependentRefCount = 0;

	// Status flags

	/** Is the adapter correctly setup */
	bool bIsInitialized:1 = false;
	/** Server only variable set when the object is part of the replication system */
	bool bIsReplicating:1 = false;

	// Configuration flags 

	/** By default objects will be always relevant. Use FRootObjectSettings to customize the object. */
	bool bIsAlwaysRelevant:1 = true;
	/** When true the object will not be relevant until an object it is replicating with is also relevant. */
	bool bIsNotRouted:1 = false;
	/** When true we automatically stop replication when the object does not have any objects to replicate with anymore. */
	bool bOnlyReplicateWhenLinked:1 = false;
};

} // end namespace UE::Net