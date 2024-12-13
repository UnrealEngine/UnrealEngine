// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AsyncMessageId.h"
#include "HAL/Platform.h"	// For uint64 type declaration
#include "StructUtils/StructView.h"

#include "AsyncMessage.generated.h"

/**
 * A single async message which has been queued for broadcasting, and listeners are
 * interested in receiving the data from.
 *
 * Async Message Messages contain some data about when, where, and how the message was queued
 * which make it possible to synchronize game state across multiple threads with messages. 
 */
USTRUCT(BlueprintType)
struct ASYNCMESSAGESYSTEM_API FAsyncMessage final
{
	GENERATED_BODY()
public:
	
	FAsyncMessage() = default;
	
	FAsyncMessage(
		const FAsyncMessageId& MessageId,
		const FAsyncMessageId& MessageSourceId,
		const double MessageTimestamp,
		const uint64 CurrentFrame,
		const uint32 ThreadQueuedFrom,
		const uint32 MessageSequenceCounter,
		FConstStructView InPayloadData);

	/**
	 * Returns this message's unique ID which listeners use to bind to it. 
	 */
	FAsyncMessageId GetMessageId() const;

	/**
	 * Sets the current message id which this FAsyncMessage represents to another message
	 * 
	 * @param NewMessageId The new message Id to set
	 */
	void SetMessageId(const FAsyncMessageId& NewMessageId);

	/**
	 * Returns this the source message which caused this message to be queued
	 */
	FAsyncMessageId GetMessageSourceId() const;
	
	/**
	 * Returns the timestamp which this message message was queued on.
	 */
	double GetQueueTimestamp() const;

	/**
	 * Returns the frame (GFrameNumber) of which this message was queued for broadcast.
	 */
	uint64 GetQueueFrame() const;

	/**
	 * Returns the thread Id from which this message was queued from ( FPlatformTLS::GetCurrentThreadId() )
	 */
	uint32 GetThreadQueuedFromThreadId() const;
	
	/**
	 * Returns the “sequence ID” of this message.
	 * If there are multiple of the same message queued for broadcast on a single frame,
	 * then this sequence ID can be used to order them and determine which was queued first if desired.	 
	 */
	uint32 GetSequenceId() const;

	/**
	 * Get the mutable payload data associated with this async message.
	 */
	FStructView GetPayloadView();

	/**
	 * Get the const payload data associated with this async message.
	 */
	FConstStructView GetPayloadView() const;

	/**
	 * Returns the typed data pointer of this message's payload. Nullptr if the payload is invalid.
	 */
	template<typename TDataType>
	TDataType* GetPayloadData() const
	{
		return PayloadCopy.GetPtr<TDataType>();
	}

	
	FORCEINLINE void AddReferencedObjects(FReferenceCollector& Collector)
	{
		PayloadCopy.AddStructReferencedObjects(Collector);
	}

private:
	
	/**
	 * The Async message Id which this message is a part of. 
	 */
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category="Async Message", meta = (AllowPrivateAccess = "true"))
	FAsyncMessageId MessageId = FAsyncMessageId::Invalid;

	/**
	 * The source of this message. This might be different from the "MessageId", because this could be a parent message which
	 * is being triggered by a child message. In that case, the "MessageId" would be the parent message, and the "MessageSourceId" would be the
	 * actual child message which had triggered.
	 *
	 * For example, if "message.colors.red" is a child message of "message.colors", then the "MessageId" would be "message.colors" and
	 * the MessageSourceId would be "message.colors.red".
	 *
	 * If the MessageSourceId and MessageId are the same value, then that means that this is the childmost message.
	 */
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category="Async Message", meta = (AllowPrivateAccess = "true"))
	FAsyncMessageId MessageSourceId = FAsyncMessageId::Invalid;

	/**
	 * The time at which this message was queued ( FApp::GetCurrentTime() )
	 */
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category="Async Message", meta = (AllowPrivateAccess = "true"))
	double QueueTime = 0.0;

	/**
	 * The frame at which this message was queued ( GFrameCounter )
	 */
	uint64 QueueFrame = 0;

	/**
	 * The ThreadId from which this message was queued from ( FPlatformTLS::GetCurrentThreadId() )
	 */
	uint32 ThreadQueuedFrom = 0;

	/**
	 * The sequence of this specific message if there were multiple in the message queue at one time.
	 * 
	 * This will allow async listeners to determine which message of this type was queued first if
	 * there are multiple.
	 */
	uint32 SequenceId = 0;

	/**
	 * A copy of the payload data that is created upon construction of this message.
	 * 
	 * This data is copied in the constructor of this message when the message is queued
	 * in order to make the data thread safe to access.
	 *
	 * If you would like to have more control over the payload data and how it is synconized
	 * (for example if you have a costly payload type which would be too expensive to copy)
	 * then you could make your payload struct contain a simple pointer and handle synchronization
	 * yourself with critical sections. 
	 * 
	 * TODO: When we copy the payload data, have it use a custom linear allocator on the owning message
	 * system to make it faster to copy and more cache friendly to the message system to iterate messages.
	 */
	UPROPERTY(BlueprintReadOnly, VisibleAnywhere, Category="Async Message", meta = (DisplayName="Payload", AllowPrivateAccess = "true"))
	FInstancedStruct PayloadCopy;

	// TODO: We could perhaps define a "lifetime" concept on these messages, similar to how AnimNext's
	// TraitEvents (TraitEvent.h) work, as well as consumption perhaps?	
};