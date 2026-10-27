// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VVMSocketUtil.h"
#include "VVMSocketDebuggerLog.h"

#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include "Sockets.h"

namespace Verse
{
namespace
{
// Far larger than any request, so that only a broken or hostile peer exceeds it.
constexpr uint32 MaxMessageSize = 64 * 1024 * 1024;
} // namespace

TOptional<uint32> SocketDebugger::RecvUint32BE(ISocket& Connection)
{
	uint8 Data[sizeof(uint32)];
	for (int32 Read = 0; Read != sizeof(uint32);)
	{
		int32 BytesRead;
		if (!Connection.Recv(Data + Read, sizeof(uint32) - Read, BytesRead))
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

bool SocketDebugger::SendUint32BE(ISocket& Connection, uint32 Arg)
{
	uint8 Data[sizeof(uint32)];
	Data[0] = Arg >> 24;
	Data[1] = Arg >> 16;
	Data[2] = Arg >> 8;
	Data[3] = Arg >> 0;
	for (int32 Sent = 0; Sent != sizeof(uint32);)
	{
		int32 BytesSent;
		if (!Connection.Send(Data + Sent, sizeof(uint32) - Sent, BytesSent))
		{
			return false;
		}
		Sent += BytesSent;
	}
	return true;
}

TUniquePtr<char[]> SocketDebugger::RecvCharArray(ISocket& Connection, uint32 Num)
{
	TUniquePtr<char[]> Result = ::MakeUnique<char[]>(Num);
	for (uint32 Read = 0; Read != Num;)
	{
		int32 BytesRead;
		if (!Connection.Recv(reinterpret_cast<uint8*>(Result.Get()) + Read, Num - Read, BytesRead))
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

TOptional<FString> SocketDebugger::RecvString(ISocket& Connection)
{
	TOptional<uint32> Num = RecvUint32BE(Connection);
	if (!Num)
	{
		return {};
	}
	TUniquePtr<char[]> CharArray = RecvCharArray(Connection, *Num);
	if (!CharArray)
	{
		return {};
	}
	return FString::ConstructFromPtrSize(CharArray.Get(), *Num);
}

bool SocketDebugger::SendString(ISocket& Connection, const FString& Arg)
{
	auto Utf8String = ::StringCast<UTF8CHAR>(*Arg);
	int32 Len = FCStringUtf8::Strlen(Utf8String.Get());
	if (!SendUint32BE(Connection, static_cast<uint32>(Len)))
	{
		return false;
	}
	for (int32 Sent = 0; Sent != Len;)
	{
		int32 BytesSent;
		if (!Connection.Send(reinterpret_cast<const uint8*>(Utf8String.Get()) + Sent, Len - Sent, BytesSent))
		{
			return false;
		}
		Sent += BytesSent;
	}
	return true;
}

TOptional<TSharedPtr<FJsonValue>> SocketDebugger::RecvJsonValue(ISocket& Connection)
{
	TOptional<uint32> Num = RecvUint32BE(Connection);
	if (!Num)
	{
		return {};
	}
	if (*Num > MaxMessageSize)
	{
		UE_LOGF(LogVerseVMSocketDebugger, Warning, "Verse VM debugger message of %u bytes exceeds the maximum of %u.", *Num, MaxMessageSize);
		return {};
	}
	TUniquePtr<char[]> Array = RecvCharArray(Connection, *Num);
	if (!Array)
	{
		return {};
	}
	TStringView<char> StringView{Array.Get(), static_cast<int32>(*Num)};
	TSharedRef<TJsonStringViewReader<char>> Reader = TJsonStringViewReader<char>::Create(StringView);
	TSharedPtr<FJsonValue> Value;
	if (!FJsonSerializer::Deserialize(*Reader, Value))
	{
		UE_LOGF(LogVerseVMSocketDebugger, Warning, "Verse VM debugger message isn't JSON.");
		return TSharedPtr<FJsonValue>{};
	}
	return Value;
}

bool SocketDebugger::SendJsonObject(ISocket& Connection, const TSharedRef<FJsonObject>& Object)
{
	FString String;
	// The result is not TSharedRef<TJsonWriter<>>, but some other instantiation.
	auto Writer = TJsonWriterFactory<>::Create(&String);
	if (!FJsonSerializer::Serialize(Object, Writer))
	{
		return false;
	}
	if (!SendString(Connection, String))
	{
		return false;
	}
	return true;
}
} // namespace Verse

#endif
