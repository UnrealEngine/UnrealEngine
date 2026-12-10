// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "UObject/Class.h"

#include "TaggedPropertySerializationTest.generated.h"

#if WITH_TESTS

USTRUCT()
struct FTestTaggedPropertySerializationBoolArray
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<bool> Array;
};

USTRUCT()
struct FTestTaggedPropertySerializationInt32Array
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<int32> Array;
};

/** A native serializer that declines to serialize, falling back to tagged property serialization. */
USTRUCT()
struct FTestTaggedPropertySerializationDeclined
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 Value = 0;

	bool Serialize(FArchive&) { return false; }
};

template <>
struct TStructOpsTypeTraits<FTestTaggedPropertySerializationDeclined> : public TStructOpsTypeTraitsBase2<FTestTaggedPropertySerializationDeclined>
{
	enum { WithSerializer = true };
};

/** A native serializer that serializes the value itself. */
USTRUCT()
struct FTestTaggedPropertySerializationAccepted
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 Value = 0;

	bool Serialize(FArchive& Ar)
	{
		Ar << Value;
		return true;
	}
};

template <>
struct TStructOpsTypeTraits<FTestTaggedPropertySerializationAccepted> : public TStructOpsTypeTraitsBase2<FTestTaggedPropertySerializationAccepted>
{
	enum { WithSerializer = true };
};

/**
 * A native serializer that serializes the value itself, but serializes a declining struct while doing so.
 *
 * The nested struct has no property tag of its own, so it records its format against the tag for this value. This
 * exists to verify that such a record cannot downgrade a tag for a value that really was serialized natively.
 */
USTRUCT()
struct FTestTaggedPropertySerializationAcceptedNestingDeclined
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 Value = 0;

	bool Serialize(FArchive& Ar);
};

template <>
struct TStructOpsTypeTraits<FTestTaggedPropertySerializationAcceptedNestingDeclined> : public TStructOpsTypeTraitsBase2<FTestTaggedPropertySerializationAcceptedNestingDeclined>
{
	enum { WithSerializer = true };
};

/** A native serializer that writes data and then declines, appending tagged properties after its own data. */
USTRUCT()
struct FTestTaggedPropertySerializationHybrid
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 Value = 0;

	bool Serialize(FArchive& Ar)
	{
		int32 Version = 1;
		Ar << Version;
		return false;
	}
};

template <>
struct TStructOpsTypeTraits<FTestTaggedPropertySerializationHybrid> : public TStructOpsTypeTraitsBase2<FTestTaggedPropertySerializationHybrid>
{
	enum { WithSerializer = true };
};

USTRUCT()
struct FTestTaggedPropertySerializationSerializeTypes
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FTestTaggedPropertySerializationDeclined Declined;

	UPROPERTY()
	FTestTaggedPropertySerializationAccepted Accepted;

	UPROPERTY()
	FTestTaggedPropertySerializationAcceptedNestingDeclined AcceptedNestingDeclined;

	UPROPERTY()
	TArray<FTestTaggedPropertySerializationDeclined> DeclinedArray;

	UPROPERTY()
	TArray<FTestTaggedPropertySerializationDeclined> EmptyDeclinedArray;

	UPROPERTY()
	FTestTaggedPropertySerializationHybrid Hybrid;

	UPROPERTY()
	TArray<FTestTaggedPropertySerializationHybrid> HybridArray;

	UPROPERTY()
	int32 Int32Value = 0;
};

#endif // WITH_TESTS
