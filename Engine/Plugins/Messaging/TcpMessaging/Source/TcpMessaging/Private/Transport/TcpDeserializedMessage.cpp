// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Transport/TcpDeserializedMessage.h"
#include "Async/TaskGraphInterfaces.h"
#include "TcpMessagingPrivate.h"
#include "Backends/JsonStructDeserializerBackend.h"
#include "Serialization/ArrayReader.h"
#include "StructDeserializer.h"


/* FTcpDeserializedMessage structors
*****************************************************************************/

FTcpDeserializedMessage::FTcpDeserializedMessage(const TSharedPtr<IMessageAttachment, ESPMode::ThreadSafe>& InAttachment, bool bInReceivedOverLoopback)
	: Attachment(InAttachment)
	, MessageData(nullptr)
	, bReceivedOverLoopback(bInReceivedOverLoopback)
{ }


FTcpDeserializedMessage::~FTcpDeserializedMessage()
{
	if (MessageData != nullptr)
	{
		if (UScriptStruct* TypeInfoPtr = TypeInfo.Get())
		{
			TypeInfoPtr->DestroyStruct(MessageData);
		}

		FMemory::Free(MessageData);
		MessageData = nullptr;
	}
}


/* FTcpDeserializedMessage interface
 *****************************************************************************/

bool FTcpDeserializedMessage::Deserialize(const TSharedPtr<FArrayReader, ESPMode::ThreadSafe>& Message)
{
	FArrayReader& MessageReader = Message.ToSharedRef().Get();
	DeserializeFailure.Reset();
	bUnknownType = false;

	// Note that some complex values are deserialized manually here, so that we
	// can sanity check their values. @see FTcpSerializeMessageTask::DoTask()
	MessageReader.ArMaxSerializeSize = NAME_SIZE;

	UScriptStruct* TypeInfoPtr = nullptr;
	// Peer-supplied: anything outside printable ASCII becomes '?' and the length is capped before it reaches a log line.
	FString SafeTypeName;

	// Peer-supplied bytes: a read that ran out or overflowed leaves the archive in error, which is reported before any value is judged.
	auto HeaderUnreadable = [&MessageReader, &SafeTypeName, this]()
	{
		if (!MessageReader.IsError())
		{
			return false;
		}
		DeserializeFailure = FString::Printf(TEXT("header of a '%s' could not be read"), *SafeTypeName);
		return true;
	};

	// message type info
	{
		FTopLevelAssetPath MessageType;
		MessageReader << MessageType;
		// A short read leaves the name's storage unread; nothing of it is formatted or logged.
		if (MessageReader.IsError())
		{
			DeserializeFailure = TEXT("message type could not be read");
			return false;
		}
		SafeTypeName = MessageType.ToString().Left(128);
		for (TCHAR& Char : SafeTypeName.GetCharArray())
		{
			if (Char != TEXT('\0') && (Char < TEXT(' ') || Char > TEXT('~')))
			{
				Char = TEXT('?');
			}
		}

		while (IsGarbageCollectingAndLockingUObjectHashTables())
		{
			// Wait for garbage collector
			FPlatformProcess::Sleep(0.1f);
		}
		TypeInfoPtr = FindObjectSafe<UScriptStruct>(MessageType);

		TypeInfo = TypeInfoPtr;
		if (!TypeInfo.IsValid(false, true))
		{
			DeserializeFailure = FString::Printf(TEXT("unknown message type '%s'"), *SafeTypeName);
			bUnknownType = true;
			return false;
		}
	}
	check(TypeInfoPtr);

	// sender address
	{
		MessageReader << Sender;
	}

	// recipient addresses
	{
		int32 NumRecipients = 0;
		MessageReader << NumRecipients;

		if (HeaderUnreadable())
		{
			return false;
		}

		if ((NumRecipients < 0) || (NumRecipients > TCP_MESSAGING_MAX_RECIPIENTS))
		{
			DeserializeFailure = FString::Printf(TEXT("%d recipients in a '%s'"), NumRecipients, *SafeTypeName);
			return false;
		}

		Recipients.Empty(NumRecipients);

		while (0 < NumRecipients--)
		{
			MessageReader << *::new(Recipients) FMessageAddress;
		}
	}

	// message scope
	{
		MessageReader << Scope;

		if (HeaderUnreadable())
		{
			return false;
		}

		if (Scope > EMessageScope::All)
		{
			DeserializeFailure = FString::Printf(TEXT("scope %d in a '%s'"), (int32)Scope, *SafeTypeName);
			return false;
		}
	}

	// time sent & expiration
	{
		MessageReader << TimeSent;
		MessageReader << Expiration;
	}

	// annotations
	{
		int32 NumAnnotations = 0;
		MessageReader << NumAnnotations;

		if (HeaderUnreadable())
		{
			return false;
		}

		if (NumAnnotations > TCP_MESSAGING_MAX_ANNOTATIONS)
		{
			DeserializeFailure = FString::Printf(TEXT("%d annotations in a '%s'"), NumAnnotations, *SafeTypeName);
			return false;
		}

		while (0 < NumAnnotations--)
		{
			FName Key;
			FString Value;

			MessageReader << Key;
			MessageReader << Value;

			Annotations.Add(Key, Value);
		}
	}

	// Covers the time, expiration and annotation values read above.
	if (HeaderUnreadable())
	{
		return false;
	}

	// create message body
	MessageData = FMemory::Malloc(TypeInfoPtr->GetStructureSize());
	TypeInfoPtr->InitializeStruct(MessageData);

	// deserialize message body
	FJsonStructDeserializerBackend Backend(MessageReader);

	if (!FStructDeserializer::Deserialize(MessageData, *TypeInfoPtr, Backend))
	{
		DeserializeFailure = FString::Printf(TEXT("body of a '%s'"), *SafeTypeName);
		return false;
	}

	return true;
}


/* IMessageContext interface
 *****************************************************************************/

const TMap<FName, FString>& FTcpDeserializedMessage::GetAnnotations() const
{
	return Annotations;
}


TSharedPtr<IMessageAttachment, ESPMode::ThreadSafe> FTcpDeserializedMessage::GetAttachment() const
{
	return Attachment;
}


const FDateTime& FTcpDeserializedMessage::GetExpiration() const
{
	return Expiration;
}


const void* FTcpDeserializedMessage::GetMessage() const
{
	return MessageData;
}


const TWeakObjectPtr<UScriptStruct>& FTcpDeserializedMessage::GetMessageTypeInfo() const
{
	return TypeInfo;
}


TSharedPtr<IMessageContext, ESPMode::ThreadSafe> FTcpDeserializedMessage::GetOriginalContext() const
{
	return nullptr;
}


const TArray<FMessageAddress>& FTcpDeserializedMessage::GetRecipients() const
{
	return Recipients;
}


EMessageScope FTcpDeserializedMessage::GetScope() const
{
	return Scope;
}

EMessageFlags FTcpDeserializedMessage::GetFlags() const
{
	return EMessageFlags::None;
}


const FMessageAddress& FTcpDeserializedMessage::GetSender() const
{
	return Sender;
}


const FMessageAddress& FTcpDeserializedMessage::GetForwarder() const
{
	return Sender;
}


ENamedThreads::Type FTcpDeserializedMessage::GetSenderThread() const
{
	return ENamedThreads::AnyThread;
}


const FDateTime& FTcpDeserializedMessage::GetTimeForwarded() const
{
	return TimeSent;
}


const FDateTime& FTcpDeserializedMessage::GetTimeSent() const
{
	return TimeSent;
}


bool FTcpDeserializedMessage::IsReceivedOverLoopback() const
{
	return bReceivedOverLoopback;
}
