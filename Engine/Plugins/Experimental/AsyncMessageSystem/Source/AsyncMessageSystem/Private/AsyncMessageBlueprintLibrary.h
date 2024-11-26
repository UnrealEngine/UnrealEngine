// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AsyncMessageId.h"
#include "InstancedStruct.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "AsyncMessageBlueprintLibrary.generated.h"

/**
 * Blueprint function library for the Async Message System
 */
UCLASS()
class UAsyncMessageSystemBlueprintLibrary final : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:

	/**
	 * Queues the given async message for broadcast the next time that this
	 * message system processes its message queue
	 *
	 * @param MessageId		The message that you would like to queue for broadcasting
	 * @param Payload		The payload data of this message. This payload data will be COPIED to the message queue to
	 *						to make it safe for listeners on other threads. 
	 *
	 * @return True if this message had an listeners bound to it and it was successfully queued
	 */
	UFUNCTION(BlueprintCallable, Category = "Async Messages", meta=(WorldContext="WorldContextObject", ReturnDisplayName = "Success"))
	static bool QueueAsyncMessageForBroadcast(
		UObject* WorldContextObject,
		const FAsyncMessageId& MessageId,
		const FInstancedStruct& Payload);

	/**
	 * Get the string representation of the given Async Message Id.
	 * 
	 * @param MessageId The Message Id to get the string representation of
	 * @return The String representation of the give async message Id
	 */
	UFUNCTION(BlueprintPure, Category = "Utilities|String", meta=(DisplayName = "To String (Async Message Id)", CompactNodeTitle = "->", BlueprintAutocast))
	static FString Conv_AsyncMessageIdToString(const FAsyncMessageId& MessageId);
};
