// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Net/Serialization/FastArraySerializer.h"
#include "InputTriggers.h"

#include "VerseInputReplicatedBindingData.generated.h"

class UInputAction;
class UVerseReplicatedInputDataComponent;

/**
 * A struct that is used to communicate which input events that the client should bind to
 * for a given input action.
 */
USTRUCT()
struct FVerseReplicatedInputBindingData : public FFastArraySerializerItem
{
	GENERATED_BODY()

	FVerseReplicatedInputBindingData() = default;
	
	FVerseReplicatedInputBindingData(
		const UInputAction* InAction,
		const ETriggerEvent InEvents);

	void PreReplicatedRemove(const struct FVerseReplicatedInputBindingDataArray& InArraySerializer);
	void PostReplicatedAdd(const struct FVerseReplicatedInputBindingDataArray& InArraySerializer);
	void PostReplicatedChange(const struct FVerseReplicatedInputBindingDataArray& InArraySerializer);

	UPROPERTY()
	TObjectPtr<const UInputAction> BoundAction = nullptr;
	
	UPROPERTY()
	uint32 BoundEventTypesInt = 0u;
};

/**
 * Fast serializable array to handle replication of the desired input event bindings in verse code.
 * Since the Verse code only runs on the server, but player input is only on the client, we need to
 * replicate the desired bindings from the Verse code back down to the clients so that we can then
 * replicate the actual player input back up to the Verse code running on the server.
 * 
 * This array is how we notify the client of which input events that Verse wants to listen to. 
 */
USTRUCT()
struct FVerseReplicatedInputBindingDataArray : public FFastArraySerializer
{
	GENERATED_BODY()

	FVerseReplicatedInputBindingDataArray();

	//~FFastArraySerializer contract
	bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParms);
	//~End of FFastArraySerializer contract
	
	/**
	* Given the ActionToAdd, add an entry in this array if we need to
	* If we already have an entry in the array for ActionToAdd, then we will just modify its TriggerEvent.
	* 
	* If InEvents is "None", then we will remove the entry in this array for the given action if there is one.
	* 
	* This will call the necessary "MarkItemDirty" functions as needed to trigger delta serialization. 
	*/
	void SetTriggerEventsForAction(const UInputAction* ActionToAdd, const ETriggerEvent InEvents);
	
	/** Set the "owner" of this array, which is the component that sets up the input bindings on the client. */
	void SetOwner(UVerseReplicatedInputDataComponent* NewOwner);
	
	UVerseReplicatedInputDataComponent* GetOwner() const;
	
	const TArray<FVerseReplicatedInputBindingData>& GetBindings() const;

	// Method to remove all the input binding data (helpful when the verse replicated input component shuts down)
	void RemoveAllEntries();
	
private:

	int32 RemoveAllEntriesForAction(const UInputAction* ActionToRemove);
	void AddEntryForAction(const UInputAction* ActionToAdd, const ETriggerEvent InEvents);

	UPROPERTY()
	TArray<FVerseReplicatedInputBindingData> Entries;
	
	/**
	 * The owning verse input component so we can notify the client to bind to the UInputComponent when things change
	 */
	UPROPERTY(Transient, NotReplicated)
	TObjectPtr<UVerseReplicatedInputDataComponent> Owner = nullptr;
};

template<>
struct TStructOpsTypeTraits<FVerseReplicatedInputBindingDataArray> : public TStructOpsTypeTraitsBase2<FVerseReplicatedInputBindingDataArray>
{
	enum
	{
		WithNetDeltaSerializer = true,
	};
};