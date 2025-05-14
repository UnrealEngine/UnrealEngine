// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/TypeHash.h"
#include "Containers/UnrealString.h"

namespace RewindDebugger
{

/**
 * Struct representing an object (single UObject or a child element of a UObject) tracked by Unreal Insight traces.
 * This struct is used to represent the data traced by UE::ObjectTrace::FObjectId
 */
struct FObjectId
{
	static constexpr uint64 InvalidId = 0;

	FObjectId() = default;

	explicit FObjectId(const uint64 MainId, const uint64 ChildElementId = InvalidId)
		: ObjectId(MainId)
		, ChildElementId(ChildElementId)
	{
	}

	/**
	 * Identifier associated to a UObject recorded using TRACE_OBJECT* macros.
	 * @return Identifier associated to a given UObject in traces.
	 */
	uint64 GetMainId() const
	{
		return ObjectId;
	}

	/**
	 * Optional identifier to allow multiple non-UObject based child elements of a given UObject to be represented in the traces.
	 * @return Identifier of the child element if specified, InvalidId otherwise.
	 * @see GetObjectId
	 */
	uint64 GetChildElementId() const
	{
		return ChildElementId;
	}

	/**
	 * @return Whether the current gameplay object identifier is used to represent a child element.
	 */
	bool IsChildElement() const
	{
		return ChildElementId != InvalidId;
	}

	/**
	 * @return Whether the current gameplay object identifier was set to represent a UObject, or one of its children.
	 */
	bool IsSet() const
	{
		return ObjectId != InvalidId;
	}

	bool operator==(const FObjectId& Other) const = default;

	bool operator<(const FObjectId& Other) const
	{
		return ObjectId < Other.ObjectId && ChildElementId < Other.ChildElementId;
	}

	friend FString LexToString(const FObjectId& ObjectIdentifier)
	{
		if (ObjectIdentifier.ObjectId == InvalidId)
		{
			return TEXT("Invalid");
		}

		if (ObjectIdentifier.ChildElementId == InvalidId)
		{
			return FString::Printf(TEXT("[%llX]"), ObjectIdentifier.ObjectId);
		}

		return FString::Printf(TEXT("[%llX : %llX]"), ObjectIdentifier.ObjectId, ObjectIdentifier.ChildElementId);
	}

	friend uint32 GetTypeHash(const FObjectId Identifier)
	{
		return HashCombine(GetTypeHash(Identifier.ObjectId), GetTypeHash(Identifier.ChildElementId));
	}

private:
	uint64 ObjectId = InvalidId;
	uint64 ChildElementId = InvalidId;
};

}