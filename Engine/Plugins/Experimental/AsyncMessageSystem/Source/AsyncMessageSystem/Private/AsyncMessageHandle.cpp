// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncMessageHandle.h"

const FAsyncMessageHandle FAsyncMessageHandle::Invalid = FAsyncMessageHandle();

bool FAsyncMessageHandle::IsValid() const
{
	return InternalHandle != FAsyncMessageHandle::InvalidHandleIndex;
}

uint32 FAsyncMessageHandle::GetId() const
{
	return InternalHandle;
}

FAsyncMessageId FAsyncMessageHandle::GetBoundMessageId() const
{
	return BoundMessage;
}

FString FAsyncMessageHandle::ToString() const
{
	return FString::Printf(TEXT("%u"), InternalHandle);
}

bool FAsyncMessageHandle::operator==(const FAsyncMessageHandle& Other) const
{
	return InternalHandle == Other.InternalHandle; 
}

bool FAsyncMessageHandle::operator!=(const FAsyncMessageHandle& Other) const
{
	return InternalHandle != Other.InternalHandle; 
}

bool FAsyncMessageHandle::operator>=(const FAsyncMessageHandle& Other) const
{
	return InternalHandle >= Other.InternalHandle;
}

bool FAsyncMessageHandle::operator<(const FAsyncMessageHandle& Other) const
{
	return InternalHandle < Other.InternalHandle;
}

uint32 GetTypeHash(const FAsyncMessageHandle& InMapping)
{
	return GetTypeHash(InMapping.InternalHandle);
}

//////////////////////////////////////////////////////////
// Internal creation of message handles...
FAsyncMessageHandle::FAsyncMessageHandle(const uint32 InHandleValue, const FAsyncMessageId InBoundMessage)
	: InternalHandle(InHandleValue)
	, BoundMessage(InBoundMessage)
{
	checkf(InHandleValue != InvalidHandleIndex, TEXT("'%ud' is an invalid value for FAsyncMessageHandle!"), InHandleValue);
	checkf(BoundMessage.IsValid(), TEXT("'%s' is an invalid FAsyncMessageId to create a handle for!"), *BoundMessage.ToString());
}