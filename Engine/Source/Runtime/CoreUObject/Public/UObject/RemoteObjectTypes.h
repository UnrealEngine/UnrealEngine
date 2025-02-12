// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Templates/TypeHash.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"

class UObject;
class FArchive;

struct FRemoteServerId
{
	friend struct FRemoteObjectId;

	FRemoteServerId() = default;
	explicit FRemoteServerId(uint32 InId)
		: Id(InId)
	{
		checkf(Id < (1 << 10), TEXT("Remote server id can only be a 10-bit value, got: %u"), Id);
	}
	uint32 GetIdNumber() const
	{
		return Id;
	}
	FString ToString() const
	{
		return FString::FromInt(Id);
	}
	bool IsValid() const
	{
		return Id != 0;
	}
	bool operator == (FRemoteServerId Other) const
	{
		return Id == Other.Id;
	}
	bool operator != (FRemoteServerId Other) const
	{
		return Id != Other.Id;
	}
	bool operator < (FRemoteServerId Other) const
	{
		return Id < Other.Id;
	}
	bool operator <= (FRemoteServerId Other) const
	{
		return Id <= Other.Id;
	}
	void operator = (FRemoteServerId Other)
	{
		Id = Other.Id;
	}

	friend COREUOBJECT_API FArchive& operator<<(FArchive& Ar, FRemoteServerId& Id);

private:
	uint32 Id = 0;
};

struct FRemoteObjectId
{
private:
	union
	{
		struct
		{
			uint64 SerialNumber : 54;
			uint64 ServerId : 10;
		};
		uint64 Id = 0;
	};

public:

	FRemoteObjectId() = default;

	FRemoteObjectId(FRemoteServerId InServerId, uint64 InSerialNumber)
		: SerialNumber(InSerialNumber)
		, ServerId(InServerId.Id)
	{
	}

	explicit COREUOBJECT_API FRemoteObjectId(const UObjectBase* InObject);

	FORCEINLINE uint32 GetTypeHash() const
	{
		return ::GetTypeHash(Id);
	}

	FORCEINLINE bool operator==(const FRemoteObjectId& Other) const
	{
		return Id == Other.Id;
	}
	FORCEINLINE bool operator!=(const FRemoteObjectId& Other) const
	{
		return Id != Other.Id;
	}
	FORCEINLINE bool operator<(const FRemoteObjectId& Other) const
	{
		return Id < Other.Id;
	}
	FORCEINLINE bool operator<=(const FRemoteObjectId& Other) const
	{
		return Id <= Other.Id;
	}
	FORCEINLINE bool operator>(const FRemoteObjectId& Other) const
	{
		return Id > Other.Id;
	}
	FORCEINLINE bool operator>=(const FRemoteObjectId& Other) const
	{
		return Id >= Other.Id;
	}
	FORCEINLINE bool IsValid() const
	{
		return *this != FRemoteObjectId();
	}

	FORCEINLINE uint64 GetIdNumber() const
	{
		return Id;
	}
	
	FORCEINLINE FRemoteServerId GetServerId() const
	{
		return FRemoteServerId(ServerId);
	}

	FORCEINLINE FString ToString() const
	{
		return FString::Printf(TEXT("%llu-%llu"), ServerId, SerialNumber);
	}

	COREUOBJECT_API static FRemoteObjectId Generate();

	friend COREUOBJECT_API FArchive& operator<<(FArchive& Ar, FRemoteObjectId& Id);
};

FORCEINLINE uint32 GetTypeHash(const FRemoteObjectId& ObjectId)
{
	return ObjectId.GetTypeHash();
}

/**
* Structure that represents remote object pathname (noexport type)
*/
struct FRemoteObjectPathName
{
	using FNameIndexType = uint16;
	TArray<FNameIndexType> Names;
};

/**
* Structure that holds serialized remote object data chunk (< 64KB of data) (noexport type)
*/
struct FRemoteObjectBytes
{
	TArray<uint8> Bytes;
};

/**
* Structure that holds remote object memory (noexport type)
*/
struct FRemoteObjectData
{
	TArray<FName> Names;
	TArray<FRemoteObjectPathName> PathNames;
	TArray<FRemoteObjectBytes> Bytes;

	inline int32 GetNumBytes() const
	{
		int32 Num = 0;
		for (const FRemoteObjectBytes& Chunk : Bytes)
		{
			Num += Chunk.Bytes.Num();
		}
		return Num;
	}
};
