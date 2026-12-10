// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TaggedPropertySerializationTest.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TaggedPropertySerializationTest)

#if WITH_TESTS

#include "Containers/Map.h"
#include "Serialization/Formatters/JsonArchiveInputFormatter.h"
#include "Serialization/Formatters/JsonArchiveOutputFormatter.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/StructuredArchive.h"
#include "Tests/TestHarnessAdapter.h"
#include "UObject/PropertyTag.h"

bool FTestTaggedPropertySerializationAcceptedNestingDeclined::Serialize(FArchive& Ar)
{
	Ar << Value;

	FTestTaggedPropertySerializationDeclined Nested;
	FTestTaggedPropertySerializationDeclined::StaticStruct()->SerializeItem(Ar, &Nested, nullptr);

	return true;
}

namespace UE
{

/** Reads the serialize type from every tag written by tagged property serialization, keyed by property name. */
static TMap<FName, EPropertyTagSerializeType> ReadTagSerializeTypes(const TArray<uint8>& Data)
{
	TMap<FName, EPropertyTagSerializeType> SerializeTypeByName;

	FMemoryReader Ar(Data, /*bIsPersistent*/ true);
	while (!Ar.AtEnd() && !Ar.IsError())
	{
		FPropertyTag Tag;
		Ar << Tag;
		if (Tag.Name.IsNone())
		{
			break;
		}

		SerializeTypeByName.Add(Tag.Name, Tag.SerializeType);
		Ar.Seek(Ar.Tell() + Tag.Size);
	}

	return SerializeTypeByName;
}

TEST_CASE_NAMED(FTaggedPropertySerializationTest, "CoreUObject::Serialization::TaggedPropertySerialization", "[Core][UObject][EngineFilter]")
{
	SECTION("Convert TArray<bool> to TArray<int32>")
	{
		TArray<uint8> Data;
		{
			FTestTaggedPropertySerializationBoolArray Struct;
			Struct.Array = { true, false, true, false };

			FMemoryWriter Ar(Data, /*bIsPersistent*/ true);
			FTestTaggedPropertySerializationBoolArray::StaticStruct()->SerializeItem(Ar, &Struct, nullptr);
		}
		{
			FTestTaggedPropertySerializationInt32Array Struct;

			FMemoryReader Ar(Data, /*bIsPersistent*/ true);
			FTestTaggedPropertySerializationInt32Array::StaticStruct()->SerializeItem(Ar, &Struct, nullptr);

			REQUIRE(Struct.Array.Num() == 4);
			CHECK(Struct.Array[0] == 1);
			CHECK(Struct.Array[1] == 0);
			CHECK(Struct.Array[2] == 1);
			CHECK(Struct.Array[3] == 0);
		}
	#if WITH_TEXT_ARCHIVE_SUPPORT
		TArray<uint8> JsonData;
		{
			FTestTaggedPropertySerializationBoolArray Struct;
			Struct.Array = { true, false, true, false };

			FMemoryWriter Ar(JsonData, /*bIsPersistent*/ true);
			FJsonArchiveOutputFormatter Formatter(Ar);
			FStructuredArchive StructuredAr(Formatter);
			FStructuredArchiveRecord Record = StructuredAr.Open().EnterRecord();
			FStructuredArchiveSlot Slot = Record.EnterField(TEXT("Value"));
			FTestTaggedPropertySerializationBoolArray::StaticStruct()->SerializeItem(Slot, &Struct, nullptr);
		}
		{
			FTestTaggedPropertySerializationInt32Array Struct;

			FMemoryReader Ar(JsonData, /*bIsPersistent*/ true);
			FJsonArchiveInputFormatter Formatter(Ar);
			FStructuredArchive StructuredAr(Formatter);
			FStructuredArchiveRecord Record = StructuredAr.Open().EnterRecord();
			FStructuredArchiveSlot Slot = Record.EnterField(TEXT("Value"));
			FTestTaggedPropertySerializationInt32Array::StaticStruct()->SerializeItem(Slot, &Struct, nullptr);

			REQUIRE(Struct.Array.Num() == 4);
			CHECK(Struct.Array[0] == 1);
			CHECK(Struct.Array[1] == 0);
			CHECK(Struct.Array[2] == 1);
			CHECK(Struct.Array[3] == 0);
		}
	#endif
	}

	SECTION("Serialize type records how the value was serialized")
	{
		TArray<uint8> Data;
		{
			FTestTaggedPropertySerializationSerializeTypes Struct;
			Struct.Declined.Value = 1;
			Struct.Accepted.Value = 2;
			Struct.AcceptedNestingDeclined.Value = 3;
			Struct.DeclinedArray.AddDefaulted(2);
			Struct.DeclinedArray[0].Value = 4;
			Struct.DeclinedArray[1].Value = 5;
			Struct.Int32Value = 6;
			Struct.Hybrid.Value = 7;
			Struct.HybridArray.AddDefaulted(2);
			Struct.HybridArray[0].Value = 8;
			Struct.HybridArray[1].Value = 9;

			FMemoryWriter Ar(Data, /*bIsPersistent*/ true);
			FTestTaggedPropertySerializationSerializeTypes::StaticStruct()->SerializeItem(Ar, &Struct, nullptr);
		}

		const TMap<FName, EPropertyTagSerializeType> SerializeTypeByName = ReadTagSerializeTypes(Data);
		REQUIRE(SerializeTypeByName.Num() == 8);

		// A native serializer that declined to serialize wrote tagged properties, so the tag must say so.
		CHECK(SerializeTypeByName.FindRef(FName(TEXT("Declined"))) == EPropertyTagSerializeType::Property);
		CHECK(SerializeTypeByName.FindRef(FName(TEXT("DeclinedArray"))) == EPropertyTagSerializeType::Property);

		// A native serializer that serialized the value keeps the pessimistic format, including when it serialized a
		// declining struct of its own while doing so.
		CHECK(SerializeTypeByName.FindRef(FName(TEXT("Accepted"))) == EPropertyTagSerializeType::BinaryOrNative);
		CHECK(SerializeTypeByName.FindRef(FName(TEXT("AcceptedNestingDeclined"))) == EPropertyTagSerializeType::BinaryOrNative);

		// A native serializer that wrote data before declining has native data ahead of its tagged properties, so it
		// must keep the pessimistic format.
		CHECK(SerializeTypeByName.FindRef(FName(TEXT("Hybrid"))) == EPropertyTagSerializeType::BinaryOrNative);
		CHECK(SerializeTypeByName.FindRef(FName(TEXT("HybridArray"))) == EPropertyTagSerializeType::BinaryOrNative);

		// An empty container serializes no element, so there is nothing to observe and the predicted format stands.
		CHECK(SerializeTypeByName.FindRef(FName(TEXT("EmptyDeclinedArray"))) == EPropertyTagSerializeType::BinaryOrNative);

		// A property that is neither binary nor natively serialized was never mistagged.
		CHECK(SerializeTypeByName.FindRef(FName(TEXT("Int32Value"))) == EPropertyTagSerializeType::Property);

		// Rewriting the tag flags must not disturb the data.
		{
			FTestTaggedPropertySerializationSerializeTypes Struct;

			FMemoryReader Ar(Data, /*bIsPersistent*/ true);
			FTestTaggedPropertySerializationSerializeTypes::StaticStruct()->SerializeItem(Ar, &Struct, nullptr);

			CHECK(!Ar.IsError());
			CHECK(Struct.Declined.Value == 1);
			CHECK(Struct.Accepted.Value == 2);
			CHECK(Struct.AcceptedNestingDeclined.Value == 3);
			REQUIRE(Struct.DeclinedArray.Num() == 2);
			CHECK(Struct.DeclinedArray[0].Value == 4);
			CHECK(Struct.DeclinedArray[1].Value == 5);
			CHECK(Struct.EmptyDeclinedArray.IsEmpty());
			CHECK(Struct.Int32Value == 6);
			CHECK(Struct.Hybrid.Value == 7);
			REQUIRE(Struct.HybridArray.Num() == 2);
			CHECK(Struct.HybridArray[0].Value == 8);
			CHECK(Struct.HybridArray[1].Value == 9);
		}
	}
}

} // UE

#endif // WITH_TESTS
