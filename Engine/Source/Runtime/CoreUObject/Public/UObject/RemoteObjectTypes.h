// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Templates/TypeHash.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "UObject/ObjectMacros.h"

class UObjectBase;
class UObject;
class FArchive;

namespace UE::Net
{
	struct FRemoteObjectReferenceNetSerializer;
}

constexpr inline int32 REMOTE_OBJECT_SERVER_ID_BIT_SIZE = 10;
constexpr inline int32 REMOTE_OBJECT_SERIAL_NUMBER_BIT_SIZE = 53;

constexpr inline uint64 MAX_REMOTE_OBJECT_SERVER_ID = ((uint64_t)1 << REMOTE_OBJECT_SERVER_ID_BIT_SIZE) - 1;
constexpr inline uint64 MAX_REMOTE_OBJECT_SERIAL_NUMBER = ((uint64_t)1 << REMOTE_OBJECT_SERIAL_NUMBER_BIT_SIZE) - 1;

enum class ERemoteServerIdConstants : uint32
{
	Invalid = 0,
	FirstValid,
	Max = MAX_REMOTE_OBJECT_SERVER_ID,

	Database = Max,
	Asset = Max - 1,

	// Add new reserved server IDs above this line in a descending order (so the next would be Something = Max - 2)

	FirstReservedPlusOne,
	FirstReserved = FirstReservedPlusOne - 1
};

struct FRemoteServerId
{
	friend struct FRemoteObjectId;

	FRemoteServerId() = default;
	FRemoteServerId(const FRemoteServerId&) = default;
	FRemoteServerId& operator=(const FRemoteServerId&) = default;

	explicit FRemoteServerId(ERemoteServerIdConstants InId)
		: Id((uint32)InId)
	{
	}
	explicit FRemoteServerId(uint32 InId)
		: Id(InId)
	{
		checkf(Id < (uint32)ERemoteServerIdConstants::FirstReserved, TEXT("Remote server id can not be greater than %u, got: %u"), (uint32)ERemoteServerIdConstants::FirstReserved - 1, Id);
	}
	explicit COREUOBJECT_API FRemoteServerId(const FString& InText);
	COREUOBJECT_API FString ToString() const;

	uint32 GetIdNumber() const
	{
		return Id;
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
	bool IsAsset() const
	{
		return (Id == (uint32)ERemoteServerIdConstants::Asset);
	}
	bool IsDatabase() const
	{
		return (Id == (uint32)ERemoteServerIdConstants::Database);
	}

	friend COREUOBJECT_API FArchive& operator<<(FArchive& Ar, FRemoteServerId& Id);

private:

	/** 
	 * Constructor used exclusively by FRemoteObjectId::GetServerId() to bypass range changes in the other constructors 
	 */
	FRemoteServerId(uint32 InId, ERemoteServerIdConstants /*Unused*/)
		: Id(InId)
	{
	}

	uint32 Id = (uint32)ERemoteServerIdConstants::Invalid;
};

struct FRemoteObjectId
{
private:
	union
	{
		struct
		{
			uint64 Reserved : 1;	/* Reserved for static flag in NetGUID */
			uint64 SerialNumber : REMOTE_OBJECT_SERIAL_NUMBER_BIT_SIZE;
			uint64 ServerId : REMOTE_OBJECT_SERVER_ID_BIT_SIZE;
		};
		uint64 Id = 0;
	};

	FORCEINLINE uint64 GetComparableValue() const
	{
		return uint64(SerialNumber) | (uint64(ServerId) << REMOTE_OBJECT_SERIAL_NUMBER_BIT_SIZE);
	}

public:

	enum
	{
		RemoteObjectSupportCompiledIn = UE_WITH_REMOTE_OBJECT_HANDLE
	};

	FRemoteObjectId() = default;

	static FRemoteObjectId CreateFromInt(uint64 InRawId)
	{
		FRemoteObjectId RemoteObjectId;
		RemoteObjectId.Id = InRawId;
		return RemoteObjectId;
	}

	FRemoteObjectId(FRemoteServerId InServerId, uint64 InSerialNumber)
		: Reserved(0)
		, SerialNumber(InSerialNumber)
		, ServerId(InServerId.Id)
	{
		// Make sure the arguments will fit into the different bitfields.
		ensure((uint64_t)SerialNumber <= MAX_REMOTE_OBJECT_SERIAL_NUMBER);
		ensure((uint64_t)InServerId.Id <= MAX_REMOTE_OBJECT_SERVER_ID);
	}

	explicit COREUOBJECT_API FRemoteObjectId(const UObjectBase* InObject);

	FORCEINLINE uint32 GetTypeHash() const
	{
		return ::GetTypeHash(GetComparableValue());
	}

	FORCEINLINE bool operator==(const FRemoteObjectId& Other) const
	{
		// Don't compare against the Reserved bit
		return GetComparableValue() == Other.GetComparableValue();
	}
	FORCEINLINE bool operator!=(const FRemoteObjectId& Other) const
	{
		// Don't compare against the Reserved bit
		return GetComparableValue() != Other.GetComparableValue();
	}
	FORCEINLINE bool operator<(const FRemoteObjectId& Other) const
	{
		return GetComparableValue() < Other.GetComparableValue();
	}
	FORCEINLINE bool operator<=(const FRemoteObjectId& Other) const
	{
		return GetComparableValue() <= Other.GetComparableValue();
	}
	FORCEINLINE bool operator>(const FRemoteObjectId& Other) const
	{
		return GetComparableValue() > Other.GetComparableValue();
	}
	FORCEINLINE bool operator>=(const FRemoteObjectId& Other) const
	{
		return GetComparableValue() >= Other.GetComparableValue();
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
		return FRemoteServerId(ServerId, ERemoteServerIdConstants::Invalid);
	}

	FORCEINLINE bool IsAsset() const
	{
		return GetServerId().IsAsset();
	}

	COREUOBJECT_API FString ToString() const;

	COREUOBJECT_API static FRemoteObjectId Generate(UObjectBase* InObject, const TCHAR* InName, EInternalObjectFlags InInitialFlags = EInternalObjectFlags::None);

	friend COREUOBJECT_API FArchive& operator<<(FArchive& Ar, FRemoteObjectId& Id);
	friend struct UE::Net::FRemoteObjectReferenceNetSerializer;
};

FORCEINLINE uint32 GetTypeHash(const FRemoteObjectId& ObjectId)
{
	return ObjectId.GetTypeHash();
}

FORCEINLINE uint32 GetTypeHash(const FRemoteServerId& ServerId)
{
	return ServerId.GetIdNumber();
}
