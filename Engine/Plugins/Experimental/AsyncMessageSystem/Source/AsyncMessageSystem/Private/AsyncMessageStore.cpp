// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncMessageStore.h"

uint32 FAsyncMessageStore::EnqueueMessage(FAsyncMessage&& MessageToQueue, TSet<FAsyncMessageBindingOptions>& BindingTypesAddedTo)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(IAsyncMessageSystem::ProcessMessageQueueForBinding_Impl);
	
	// We want to keep track of which BindingOptions had listeners for this message ID
	BindingTypesAddedTo.Reset();
	
	FScopeLock QueueLock(&MessageQueueCriticalSection);
	
	uint32 NumQueuesAddedTo = 0u;

	// Check if there are any listeners to this event or any of its parents. If there are, add it to their binding queue
	FAsyncMessageId::WalkMessageHierarchy(MessageToQueue.GetMessageId(), [&](const FAsyncMessageId& CurrentMessageId)
	{
		// Queue this message to each of the bound options
		for (TPair<FAsyncMessageBindingOptions, FBindingOptionsMessageQueue>& Pair : MessageBindingQueues)
		{
			// Only add this message to a queue if we know that it has a listener for this particular message.
			if (Pair.Value.MessagesWithTheseBindings.Contains(CurrentMessageId) && !BindingTypesAddedTo.Contains(Pair.Key))
			{
				Pair.Value.MessageQueue->Enqueue(MoveTemp(MessageToQueue));
				++NumQueuesAddedTo;
			
				BindingTypesAddedTo.Add(Pair.Key);
			}
		}	
	});
	
	return NumQueuesAddedTo;
}

TOptional<FAsyncMessage> FAsyncMessageStore::GetNextMessageForBindingOption(const FAsyncMessageBindingOptions& Binding)
{
	// TODO: We can probably have one big lock for this instead of locking on access internally like this
	FScopeLock QueueLock(&MessageQueueCriticalSection);	

	if (FBindingOptionsMessageQueue* QueueContainer = MessageBindingQueues.Find(Binding))
	{
		FAsyncMessage OutMessage {};
		if (QueueContainer->MessageQueue->Dequeue(OutMessage))
		{			
			return OutMessage;
		}
	}
	
	return TOptional<FAsyncMessage>{};
}

void FAsyncMessageStore::AddMessageToBinding(const FAsyncMessageId& MessageId, const FAsyncMessageBindingOptions& Binding)
{
	FScopeLock QueueLock(&MessageQueueCriticalSection);
	
	FBindingOptionsMessageQueue& QueueData = MessageBindingQueues.FindOrAdd(Binding);

	// Keep track of how many listeners are bound to this message with these binding options
	uint32& Count = QueueData.MessagesWithTheseBindings.FindOrAdd(MessageId, /* default value */ 0u);
	++Count;
}

bool FAsyncMessageStore::RemoveMessageFromBinding(const FAsyncMessageId& MessageId, const FAsyncMessageBindingOptions& Binding)
{
	FScopeLock QueueLock(&MessageQueueCriticalSection);

	// If we have no messages that match this binding, then there is nothing to be done
	FBindingOptionsMessageQueue* QueueData = MessageBindingQueues.Find(Binding);
	if (!QueueData)
	{
		return false;
	}

	// Decremen the count of how many messages of this ID are on this binding option
	if (uint32* Count = QueueData->MessagesWithTheseBindings.Find(MessageId))
	{
		(*Count)--;

		// If there are no more, then we can remove this message ID from the data store
		if ((*Count) == 0u)
		{
			// Return true if successfully removed
			return QueueData->MessagesWithTheseBindings.Remove(MessageId) > 0;
		}
	}

	// Otherwise there are still other references to this message bound to this binding, so don't remove it
	return false;
}