// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncMessageId.h"
#include "GameplayTagContainer.h"

// A message with an empty gameplay tag is considered invalid
const FAsyncMessageId FAsyncMessageId::Invalid = {};

FAsyncMessageId::FAsyncMessageId(const FName MessageName)
	: InternalMessageTag(FGameplayTag::RequestGameplayTag(MessageName))
{
}

FAsyncMessageId::FAsyncMessageId(const FGameplayTag& MessageTag)
	: InternalMessageTag(MessageTag)
{
}

bool FAsyncMessageId::IsValid() const
{
	return InternalMessageTag.IsValid();
}

FName FAsyncMessageId::GetMessageName() const
{
	return InternalMessageTag.GetTagName();
}

FString FAsyncMessageId::ToString() const
{
	return InternalMessageTag.ToString();
}

FAsyncMessageId FAsyncMessageId::GetParentMessageId() const
{
	return FAsyncMessageId(InternalMessageTag.RequestDirectParent());
}

bool FAsyncMessageId::operator==(const FAsyncMessageId& Other) const
{
	return InternalMessageTag == Other.InternalMessageTag;
}

bool FAsyncMessageId::operator!=(const FAsyncMessageId& Other) const
{
	return !(*this == Other);
}

uint32 GetTypeHash(const FAsyncMessageId& InMessageId)
{
	// Just use the internal FName for the hash type of 
	return GetTypeHash(InMessageId.InternalMessageTag);
}

void FAsyncMessageId::WalkMessageHierarchy(const FAsyncMessageId StartingMessage, TFunction<void(const FAsyncMessageId MessageId)> ForEachMessageFunc)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FAsyncMessageId::WalkMessageHierarchy);

	if (!ensure(StartingMessage.IsValid()))
	{
		return;
	}
	
	FAsyncMessageId CurrentMessageId = StartingMessage;	

	while (CurrentMessageId.IsValid())
	{		
		// "Visit" this message
		ForEachMessageFunc(CurrentMessageId);

		// Next we will find the parent message
		CurrentMessageId = CurrentMessageId.GetParentMessageId();
	}
}