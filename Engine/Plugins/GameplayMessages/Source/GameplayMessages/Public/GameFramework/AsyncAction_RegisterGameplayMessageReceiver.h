// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Kismet/BlueprintAsyncActionBase.h"
#include "GameplayMessageRouter.h"
#include "GameplayMessageTypes.h"

#include "AsyncAction_RegisterGameplayMessageReceiver.generated.h"

#define UE_API GAMEPLAYMESSAGES_API

class UAsyncAction_RegisterGameplayMessageReceiver;

// Proxy object pin will be hidden in K2Node_GameplayMessageAsyncAction. Is used to get a reference to the object triggering the delegate for the follow up call of 'GetPayload'.
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FAsyncGameplayMessageDelegate, UAsyncAction_RegisterGameplayMessageReceiver*, ProxyObject);


UCLASS(MinimalAPI, BlueprintType, meta = (ExposedAsyncProxy = "AsyncTask", HasDedicatedAsyncNode))
class UAsyncAction_RegisterGameplayMessageReceiver : public UBlueprintAsyncActionBase
{
	GENERATED_BODY()

public:
	/**
	* Asynchronously waits for a gameplay message to be broadcasted on the specified channel.
	* 
	* @param Channel			The message channel to listen for
	* @param MatchType			The rule used for matching the receiver's channel with the broadcasted channel
	* @param bTriggerForSaved	If a message has previously been saved to this channel, immediately trigger a MessageReceived event with this message
	* @param ActorContext		***Not functional yet*** Rather than every message being sent globally, it is possible to broadcast a message with an optional actor context. Only message receivers that have registered with the same actor's context will receive that message.
	*/
	UFUNCTION(BlueprintCallable, Category = Messaging, meta=(WorldContext="WorldContextObject", BlueprintInternalUseOnly="true"))
	static UE_API UAsyncAction_RegisterGameplayMessageReceiver* RegisterGameplayMessageReceiver(UObject* WorldContextObject, FEventMessageTag Channel, UScriptStruct* PayloadType, EGameplayMessageMatchType MatchType = EGameplayMessageMatchType::ExactMatch, AActor* ActorContext = nullptr);

	/**
	* Attempt to copy the payload received from the broadcasted gameplay message into the specified wildcard.
	* The wildcard's type must match the type from the received message.
	* 
	* @param OutPayload		The wildcard reference the payload should be copied into
	* @return				If the copy was a success
	*/
	UFUNCTION(BlueprintCallable, CustomThunk, Category = "Messaging", meta = (CustomStructureParam = "OutPayload"))
	UE_API bool GetPayload(UPARAM(ref) int32& OutPayload);

	DECLARE_FUNCTION(execGetPayload);

	/**
	 * Unregister this handler as a message receiver and mark it ready for destruction.
	 */
	UFUNCTION(BlueprintCallable, Category = "Messaging")
	UE_API void Unregister();

	UE_API virtual void Activate() override;
	UE_API virtual void SetReadyToDestroy() override;

public:
	/** Called when a message is broadcast on the specified channel. Use GetPayload() to request the message payload. */
	UPROPERTY(BlueprintAssignable)
	FAsyncGameplayMessageDelegate OnMessageReceived;

	/** This pin will execute during receiver registration if the specified channel has existing state saved to it. */
	UPROPERTY(BlueprintAssignable)
	FAsyncGameplayMessageDelegate HandleSavedState;

	/** Called when saved state is manually cleared from the specified channel */
	UPROPERTY(BlueprintAssignable)
	FAsyncGameplayMessageDelegate HandleStateCleared;

private:
	void HandleMessageReceived(FEventMessageTag Channel, const UScriptStruct* StructType, const void* Payload);
	void HandleMessageSavedState(FEventMessageTag Channel, const UScriptStruct* StructType, const void* Payload);
	void HandleMessageStateCleared(FEventMessageTag Channel);

private:
	const void* ReceivedMessagePayloadPtr = nullptr;

	TWeakObjectPtr<UWorld> WorldPtr;
	FEventMessageTag ChannelToRegister;
	TWeakObjectPtr<UScriptStruct> MessageStructType = nullptr;
	EGameplayMessageMatchType MessageMatchType = EGameplayMessageMatchType::ExactMatch;

	FGameplayMessageReceiverHandle ReceiverHandle;
};




#undef UE_API
