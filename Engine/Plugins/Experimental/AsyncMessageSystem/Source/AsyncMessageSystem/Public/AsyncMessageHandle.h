// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AsyncMessageId.h"
#include "Containers/UnrealString.h"	// For FString
#include "HAL/Platform.h"				// For uint32 type declaration

#include "AsyncMessageHandle.generated.h"

/**
 * Handle used to identify a bound listener to an Async Message.
 * These handles are unique to each bound listener and created by the
 * owning FAsyncMessageSystemBase that the Message was bound to.
 */
USTRUCT(BlueprintType)
struct ASYNCMESSAGESYSTEM_API FAsyncMessageHandle final
{
	GENERATED_BODY()
public:

	friend class FAsyncMessageSystemBase;

	/**
	 * Default constructor of a Message handle. This default handle will be invalid.
	 * Valid handles should only be created from an operating async message system (@see FAsyncMessageSystemBase).
	 */
	FAsyncMessageHandle() = default;

	/**
	 * Returns true if this Message handle has a valid internal ID.
	 */
	bool IsValid() const;

	/**
	 * Returns the internal ID of this handle.
	 */
	uint32 GetId() const;

	/**
	 * Returns the Message in which this handle is bound to.
	 */
	FAsyncMessageId GetBoundMessageId() const;

	/**
	 * Returns a formatted string which represents this handle's data.
	 */
	FString ToString() const;

	bool operator==(const FAsyncMessageHandle& Other) const;
	bool operator!=(const FAsyncMessageHandle& Other) const;
	bool operator>=(const FAsyncMessageHandle& Other) const;
	bool operator<(const FAsyncMessageHandle& Other) const;
	ASYNCMESSAGESYSTEM_API friend uint32 GetTypeHash(const FAsyncMessageHandle& InMapping);

	/**
	 * Represents an invalid handle which cannot have any Message listeners bound to it
	 * and means that no more Messages will be received. 
	 */
	static const FAsyncMessageHandle Invalid;

private:

	/**
	 * Private constructor for use by the message system
	 */
	FAsyncMessageHandle(const uint32 InHandleValue, const FAsyncMessageId BoundMessageId);

	/**
	 * Internal index for message handles which we consider to be invalid.
	 */
	static constexpr uint32 InvalidHandleIndex = 0u;
	
	/**
	 * The value of this internal handle.
	 */
	UPROPERTY(VisibleAnywhere, Category="Async Message")
	uint32 InternalHandle = FAsyncMessageHandle::InvalidHandleIndex;

	/**
	 * The async message that this handle is bound to.
	 */
	UPROPERTY(VisibleAnywhere, Category="Async Message")
	FAsyncMessageId BoundMessage = FAsyncMessageId::Invalid;

	// TODO: Should these handles also have a pointer back to the message system that they
	// were generated from? That might be useful in the context of having multiple different
	// message systems perhaps...
};