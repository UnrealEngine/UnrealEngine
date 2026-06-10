// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VVMSocketUtil.h"

#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include "Sockets.h"

namespace Verse
{
TOptional<uint32> SocketDebugger::RecvUint32BE(FSocket& Socket)
{
	uint8 Data[sizeof(uint32)];
	for (int32 Read = 0; Read != sizeof(uint32);)
	{
		int32 BytesRead;
		if (!Socket.Recv(Data + Read, sizeof(uint32) - Read, BytesRead))
		{
			return {};
		}
		if (BytesRead == 0)
		{
			return {};
		}
		Read += BytesRead;
	}
	uint32 Result = 0;
	Result |= Data[0] << 24;
	Result |= Data[1] << 16;
	Result |= Data[2] << 8;
	Result |= Data[3] << 0;
	return Result;
}

bool SocketDebugger::SendUint32BE(FSocket& Socket, uint32 Arg)
{
	uint8 Data[sizeof(uint32)];
	Data[0] = Arg >> 24;
	Data[1] = Arg >> 16;
	Data[2] = Arg >> 8;
	Data[3] = Arg >> 0;
	for (int32 Sent = 0; Sent != sizeof(uint32);)
	{
		int32 BytesSent;
		if (!Socket.Send(Data + Sent, sizeof(uint32) - Sent, BytesSent))
		{
			return false;
		}
		Sent += BytesSent;
	}
	return true;
}

TUniquePtr<char[]> SocketDebugger::RecvCharArray(FSocket& Socket, uint32 Num)
{
	TUniquePtr<char[]> Result = ::MakeUnique<char[]>(Num);
	for (uint32 Read = 0; Read != Num;)
	{
		int32 BytesRead;
		if (!Socket.Recv(reinterpret_cast<uint8*>(Result.Get()) + Read, Num - Read, BytesRead))
		{
			return nullptr;
		}
		if (BytesRead == 0)
		{
			return nullptr;
		}
		Read += BytesRead;
	}
	return Result;
}

TOptional<FString> SocketDebugger::RecvString(FSocket& Socket)
{
	TOptional<uint32> Num = RecvUint32BE(Socket);
	if (!Num)
	{
		return {};
	}
	TUniquePtr<char[]> CharArray = RecvCharArray(Socket, *Num);
	if (!CharArray)
	{
		return {};
	}
	return FString::ConstructFromPtrSize(CharArray.Get(), *Num);
}

TOptional<FString> SocketDebugger::RecvBoundedString(FSocket& Socket, uint32 MaxLen)
{
	TOptional<uint32> Num = RecvUint32BE(Socket);
	if (!Num)
	{
		return {};
	}
	if (*Num > MaxLen)
	{
		return {};
	}
	TUniquePtr<char[]> CharArray = RecvCharArray(Socket, *Num);
	if (!CharArray)
	{
		return {};
	}
	return FString::ConstructFromPtrSize(CharArray.Get(), *Num);
}

bool SocketDebugger::SendString(FCriticalSection* CriticalSection, FSocket& Socket, const FString& Arg)
{
	auto Utf8String = ::StringCast<UTF8CHAR>(*Arg);
	int32 Len = FCStringUtf8::Strlen(Utf8String.Get());
	FScopeLock Lock{CriticalSection};
	if (!SendUint32BE(Socket, static_cast<uint32>(Len)))
	{
		return false;
	}
	for (int32 Sent = 0; Sent != Len;)
	{
		int32 BytesSent;
		if (!Socket.Send(reinterpret_cast<const uint8*>(Utf8String.Get()) + Sent, Len - Sent, BytesSent))
		{
			return false;
		}
		Sent += BytesSent;
	}
	return true;
}

TSharedPtr<FJsonValue> SocketDebugger::RecvJsonValue(FSocket& Socket)
{
	TOptional<uint32> Num = RecvUint32BE(Socket);
	if (!Num)
	{
		return nullptr;
	}
	TUniquePtr<char[]> Array = RecvCharArray(Socket, *Num);
	if (!Array)
	{
		return nullptr;
	}
	TStringView<char> StringView{Array.Get(), *Num};
	TSharedRef<TJsonStringViewReader<char>> Reader = TJsonStringViewReader<char>::Create(StringView);
	TSharedPtr<FJsonValue> Value;
	if (!FJsonSerializer::Deserialize(*Reader, Value))
	{
		return nullptr;
	}
	return Value;
}

bool SocketDebugger::SendJsonObject(FCriticalSection* CriticalSection, FSocket& Socket, const TSharedRef<FJsonObject>& Object)
{
	FString String;
	// The result is not TSharedRef<TJsonWriter<>>, but some other instantiation.
	auto Writer = TJsonWriterFactory<>::Create(&String);
	if (!FJsonSerializer::Serialize(Object, Writer))
	{
		return false;
	}
	if (!SendString(CriticalSection, Socket, String))
	{
		return false;
	}
	return true;
}
} // namespace Verse

#endif
