// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncMessage.h"

FAsyncMessage::FAsyncMessage(
	const FAsyncMessageId& InMessageId,
	const FAsyncMessageId& InMessageSourceId,
	const double MessageTimestamp,
	const uint64 CurrentFrame,
	const uint32 InThreadQueuedFrom,
	const uint32 InMessageSequenceCount,
	FConstStructView InPayloadData)
	: MessageId(InMessageId)
	, MessageSourceId(InMessageSourceId)
	, QueueTime(MessageTimestamp)
	, QueueFrame(CurrentFrame)
	, ThreadQueuedFrom(InThreadQueuedFrom)
	, SequenceId(InMessageSequenceCount)
	, PayloadCopy(InPayloadData)	// <-- This is making a copy of the payload data!!! $$$
									// It calls the explicit FInstancedStruct(const FConstStructView InOther) constructor
									// which is going to copy the UScriptStruct.
									// This is the same as : 
									//		PayloadCopy.InitializeAs(InPayloadData.GetScriptStruct(), InPayloadData.GetMemory());
									// TODO: Use some custom linear allocator here on the message system to make the copying cheaper
{

}

double FAsyncMessage::GetQueueTimestamp() const
{
	return QueueTime;
}

uint64 FAsyncMessage::GetQueueFrame() const
{
	return QueueFrame;
}

uint32 FAsyncMessage::GetThreadQueuedFromThreadId() const
{
	return ThreadQueuedFrom;
}

uint32 FAsyncMessage::GetSequenceId() const
{
	return SequenceId;
}

FAsyncMessageId FAsyncMessage::GetMessageId() const
{
	return MessageId;
}

void FAsyncMessage::SetMessageId(const FAsyncMessageId& NewMessageId)
{
	MessageId = NewMessageId;
}

FAsyncMessageId FAsyncMessage::GetMessageSourceId() const
{
	return MessageSourceId;
}

FStructView FAsyncMessage::GetPayloadView()
{
	return FStructView(PayloadCopy);
}

FConstStructView FAsyncMessage::GetPayloadView() const
{
	return FConstStructView(PayloadCopy);
}
