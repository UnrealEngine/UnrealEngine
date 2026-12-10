// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Serialization/CompactBinaryWriter.h"

#include "IO/IoHash.h"
#include "Misc/DateTime.h"
#include "Misc/Guid.h"
#include "Misc/Timespan.h"
#include "Misc/StringBuilder.h"
#include "Serialization/BufferArchive.h"
#include "Serialization/CompactBinaryPackage.h"
#include "Serialization/CompactBinaryValidation.h"
#include "TestHarness.h"

TEST_CASE("System::Core::Serialization::CbWriter::Object", "[ApplicationContextMask][SmokeFilter]")
{
	TCbWriter<256> Writer;

	// Test Empty Object
	{
		Writer.Reset();
		Writer.BeginObject();
		Writer.EndObject();
		FCbField Field = Writer.Save();
		CHECKED_IF((ValidateCompactBinary(Field.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			CHECK(Field.IsObject());
			CHECK_FALSE(Field.AsObjectView().CreateViewIterator().HasValue());
		}
	}

	// Test Named Empty Object
	{
		Writer.Reset();
		Writer.SetName(ANSITEXTVIEW("Object"));
		Writer.BeginObject();
		Writer.EndObject();
		FCbField Field = Writer.Save();
		CHECKED_IF((ValidateCompactBinary(Field.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			CHECK(Field.IsObject());
			CHECK_FALSE(Field.AsObjectView().CreateViewIterator().HasValue());
		}
	}

	// Test Basic Object
	{
		Writer.Reset();
		Writer.BeginObject();
		Writer.SetName(ANSITEXTVIEW("Integer")).AddInteger(0);
		Writer.SetName(ANSITEXTVIEW("Float")).AddFloat(0.0f);
		Writer.EndObject();
		FCbField Field = Writer.Save();
		CHECKED_IF((ValidateCompactBinary(Field.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			CHECK(Field.IsObject());
			FCbObjectView Object = Field.AsObjectView();
			CHECK(Object[ANSITEXTVIEW("Integer")].IsInteger());
			CHECK(Object[ANSITEXTVIEW("Float")].IsFloat());
		}
	}

	// Test Uniform Object
	{
		Writer.Reset();
		Writer.BeginObject();
		Writer.SetName(ANSITEXTVIEW("Field1")).AddInteger(0);
		Writer.SetName(ANSITEXTVIEW("Field2")).AddInteger(1);
		Writer.EndObject();
		FCbField Field = Writer.Save();
		CHECKED_IF((ValidateCompactBinary(Field.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			CHECK(Field.IsObject());
			FCbObjectView Object = Field.AsObjectView();
			CHECK(Object[ANSITEXTVIEW("Field1")].IsInteger());
			CHECK(Object[ANSITEXTVIEW("Field2")].IsInteger());
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::Array", "[ApplicationContextMask][SmokeFilter]")
{
	TCbWriter<256> Writer;

	// Test Empty Array
	{
		Writer.Reset();
		Writer.BeginArray();
		Writer.EndArray();
		FCbField Field = Writer.Save();
		CHECKED_IF((ValidateCompactBinary(Field.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			CHECK(Field.IsArray());
			CHECK(Field.AsArrayView().Num() == uint64(0));
		}
	}

	// Test Named Empty Array
	{
		Writer.Reset();
		Writer.SetName(ANSITEXTVIEW("Array"));
		Writer.BeginArray();
		Writer.EndArray();
		FCbField Field = Writer.Save();
		CHECKED_IF((ValidateCompactBinary(Field.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			CHECK(Field.IsArray());
			CHECK(Field.AsArrayView().Num() == uint64(0));
		}
	}

	// Test Basic Array
	{
		Writer.Reset();
		Writer.BeginArray();
		Writer.AddInteger(0);
		Writer.AddFloat(0.0f);
		Writer.EndArray();
		FCbField Field = Writer.Save();
		CHECKED_IF((ValidateCompactBinary(Field.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			CHECK(Field.IsArray());
			FCbFieldViewIterator Iterator = Field.AsArrayView().CreateViewIterator();
			CHECK(Iterator.IsInteger());
			++Iterator;
			CHECK(Iterator.IsFloat());
			++Iterator;
			CHECK_FALSE(Iterator.HasValue());
		}
	}

	// Test Uniform Array
	{
		Writer.Reset();
		Writer.BeginArray();
		Writer.AddInteger(0);
		Writer.AddInteger(1);
		Writer.EndArray();
		FCbField Field = Writer.Save();
		CHECKED_IF((ValidateCompactBinary(Field.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			CHECK(Field.IsArray());
			FCbFieldViewIterator Iterator = Field.AsArrayView().CreateViewIterator();
			CHECK(Iterator.IsInteger());
			++Iterator;
			CHECK(Iterator.IsInteger());
			++Iterator;
			CHECK_FALSE(Iterator.HasValue());
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::Null", "[ApplicationContextMask][SmokeFilter]")
{
	TCbWriter<256> Writer;

	// Test Null
	{
		Writer.Reset();
		Writer.AddNull();
		FCbField Field = Writer.Save();
		CHECKED_IF((ValidateCompactBinary(Field.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			CHECK_FALSE(Field.HasName());
			CHECK(Field.IsNull());
		}
	}

	// Test Null with Name
	{
		Writer.Reset();
		Writer.SetName(ANSITEXTVIEW("Null"));
		Writer.AddNull();
		FCbField Field = Writer.Save();
		CHECKED_IF((ValidateCompactBinary(Field.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			CHECK(Field.GetName() == UTF8TEXTVIEW("Null"));
			CHECK(Field.HasName());
			CHECK(Field.IsNull());
		}
	}

	// Test Null Array/Object Uniformity
	{
		Writer.Reset();

		Writer.BeginArray();
		Writer.AddNull();
		Writer.AddNull();
		Writer.AddNull();
		Writer.EndArray();

		Writer.BeginObject();
		Writer.SetName(ANSITEXTVIEW("N1")).AddNull();
		Writer.SetName(ANSITEXTVIEW("N2")).AddNull();
		Writer.SetName(ANSITEXTVIEW("N3")).AddNull();
		Writer.EndObject();

		FCbFieldIterator Fields = Writer.Save();
		CHECK(ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None);
	}

	// Test Null with Save(Buffer)
	{
		Writer.Reset();
		constexpr int NullCount = 3;
		for (int Index = 0; Index < NullCount; ++Index)
		{
			Writer.AddNull();
		}
		uint8 Buffer[NullCount]{};
		FCbFieldViewIterator Fields = Writer.Save(MakeMemoryView(Buffer));
		CHECKED_IF((ValidateCompactBinaryRange(MakeMemoryView(Buffer), ECbValidateMode::All) == ECbValidateError::None))
		{
			for (int Index = 0; Index < NullCount; ++Index)
			{
				CHECK(Fields.IsNull());
				++Fields;
			}
			CHECK_FALSE(Fields.HasValue());
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::Binary", "[ApplicationContextMask][SmokeFilter]")
{
	TCbWriter<256> Writer;

	// Test Empty Binary
	{
		Writer.Reset();
		Writer.AddBinary(nullptr, 0);
		FCbField Field = Writer.Save();
		CHECKED_IF((ValidateCompactBinary(Field.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			CHECK_FALSE(Field.HasName());
			CHECK(Field.IsBinary());
			CHECK(Field.AsBinaryView().IsEmpty());
		}
	}

	// Test Basic Binary
	{
		Writer.Reset();
		const uint8 BinaryValue[] = { 1, 2, 3, 4, 5, 6 };
		Writer.SetName(ANSITEXTVIEW("Binary"));
		Writer.AddBinary(BinaryValue, sizeof(BinaryValue));
		FCbField Field = Writer.Save();
		CHECKED_IF((ValidateCompactBinary(Field.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			CHECK(Field.GetName() == UTF8TEXTVIEW("Binary"));
			CHECK(Field.HasName());
			CHECK(Field.IsBinary());
			CHECK(Field.AsBinaryView().EqualBytes(MakeMemoryView(BinaryValue)));
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::String", "[ApplicationContextMask][SmokeFilter]")
{
	TCbWriter<256> Writer;

	// Test Empty Strings
	{
		Writer.Reset();
		Writer.AddString(FAnsiStringView());
		Writer.AddString(FWideStringView());
		FCbFieldIterator Fields = Writer.Save();
		CHECKED_IF((ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			for (FCbFieldView Field : Fields)
			{
				CHECK_FALSE(Field.HasName());
				CHECK(Field.IsString());
				CHECK(Field.AsString().IsEmpty());
			}
		}
	}

	// Test Basic Strings
	{
		Writer.Reset();
		Writer.SetName(ANSITEXTVIEW("String")).AddString(ANSITEXTVIEW("Value"));
		Writer.SetName(ANSITEXTVIEW("String")).AddString(TEXTVIEW("Value"));
		FCbFieldIterator Fields = Writer.Save();
		CHECKED_IF((ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			for (FCbFieldView Field : Fields)
			{
				CHECK(Field.GetName() == UTF8TEXTVIEW("String"));
				CHECK(Field.HasName());
				CHECK(Field.IsString());
				CHECK(Field.AsString() == UTF8TEXTVIEW("Value"));
			}
		}
	}

	// Test Long Strings
	{
		Writer.Reset();
		constexpr int DotCount = 256;
		TUtf8StringBuilder<DotCount + 1> Dots;
		for (int Index = 0; Index < DotCount; ++Index)
		{
			Dots << '.';
		}
		Writer.AddString(Dots);
		Writer.AddString(FString::ChrN(DotCount, TEXT('.')));
		FCbFieldIterator Fields = Writer.Save();
		CHECKED_IF((ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			for (FCbFieldView Field : Fields)
			{
				CHECK(Field.AsString() == Dots.ToView());
			}
		}
	}

	// Test Non-ASCII String
	{
		Writer.Reset();
		WIDECHAR Value[2] = { 0xd83d, 0xde00 };
		Writer.AddString(ANSITEXTVIEW("\xf0\x9f\x98\x80"));
		Writer.AddString(FWideStringView(Value, UE_ARRAY_COUNT(Value)));
		FCbFieldIterator Fields = Writer.Save();
		CHECKED_IF((ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			for (FCbFieldView Field : Fields)
			{
				CHECK(Field.AsString() == ANSITEXTVIEW("\xf0\x9f\x98\x80"));
			}
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::Integer", "[ApplicationContextMask][SmokeFilter]")
{
	TCbWriter<256> Writer;

	auto TestInt32 = [&](int32 Value)
	{
		FCbWriter Writer;
		Writer.Reset();
		Writer.AddInteger(Value);
		FCbField Field = Writer.Save();
		CHECKED_IF((ValidateCompactBinary(Field.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			CHECK(Field.AsInt32() == Value);
			CHECK_FALSE(Field.HasError());
		}
	};

	auto TestUInt32 = [&](uint32 Value)
	{
		FCbWriter Writer;
		Writer.Reset();
		Writer.AddInteger(Value);
		FCbField Field = Writer.Save();
		CHECKED_IF((ValidateCompactBinary(Field.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			CHECK(Field.AsUInt32() == Value);
			CHECK_FALSE(Field.HasError());
		}
	};

	auto TestInt64 = [&](int64 Value)
	{
		FCbWriter Writer;
		Writer.Reset();
		Writer.AddInteger(Value);
		FCbField Field = Writer.Save();
		CHECKED_IF((ValidateCompactBinary(Field.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			CHECK(Field.AsInt64() == Value);
			CHECK_FALSE(Field.HasError());
		}
	};

	auto TestUInt64 = [&](uint64 Value)
	{
		FCbWriter Writer;
		Writer.Reset();
		Writer.AddInteger(Value);
		FCbField Field = Writer.Save();
		CHECKED_IF((ValidateCompactBinary(Field.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			CHECK(Field.AsUInt64() == Value);
			CHECK_FALSE(Field.HasError());
		}
	};

	TestUInt32(uint32(0x00));
	TestUInt32(uint32(0x7f));
	TestUInt32(uint32(0x80));
	TestUInt32(uint32(0xff));
	TestUInt32(uint32(0x0100));
	TestUInt32(uint32(0x7fff));
	TestUInt32(uint32(0x8000));
	TestUInt32(uint32(0xffff));
	TestUInt32(uint32(0x0001'0000));
	TestUInt32(uint32(0x7fff'ffff));
	TestUInt32(uint32(0x8000'0000));
	TestUInt32(uint32(0xffff'ffff));

	TestUInt64(uint64(0x0000'0001'0000'0000));
	TestUInt64(uint64(0x7fff'ffff'ffff'ffff));
	TestUInt64(uint64(0x8000'0000'0000'0000));
	TestUInt64(uint64(0xffff'ffff'ffff'ffff));

	TestInt32(int32(0x01));
	TestInt32(int32(0x80));
	TestInt32(int32(0x81));
	TestInt32(int32(0x8000));
	TestInt32(int32(0x8001));
	TestInt32(int32(0x7fff'ffff));
	TestInt32(int32(0x8000'0000));
	TestInt32(int32(0x8000'0001));

	TestInt64(int64(0x0000'0001'0000'0000));
	TestInt64(int64(0x8000'0000'0000'0000));
	TestInt64(int64(0x7fff'ffff'ffff'ffff));
	TestInt64(int64(0x8000'0000'0000'0001));
	TestInt64(int64(0xffff'ffff'ffff'ffff));
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::Float", "[ApplicationContextMask][SmokeFilter]")
{
	TCbWriter<256> Writer;

	// Test Float32
	{
		Writer.Reset();
		constexpr float Values[] = { 0.0f, 1.0f, -1.0f, UE_PI };
		for (float Value : Values)
		{
			Writer.AddFloat(Value);
		}
		FCbFieldIterator Fields = Writer.Save();
		CHECKED_IF((ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			const float* CheckValue = Values;
			for (FCbFieldView Field : Fields)
			{
				CHECK(Field.AsFloat() == *CheckValue++);
				CHECK_FALSE(Field.HasError());
			}
		}
	}

	// Test Float64
	{
		Writer.Reset();
		constexpr double Values[] = { 0.0f, 1.0f, -1.0f, UE_PI, 1.9999998807907104, 1.9999999403953552, 3.4028234663852886e38, 6.8056469327705771e38 };
		for (double Value : Values)
		{
			Writer.AddFloat(Value);
		}
		FCbFieldIterator Fields = Writer.Save();
		CHECKED_IF((ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			const double* CheckValue = Values;
			for (FCbFieldView Field : Fields)
			{
				CHECK(Field.AsDouble() == *CheckValue++);
				CHECK_FALSE(Field.HasError());
			}
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::Bool", "[ApplicationContextMask][SmokeFilter]")
{
	TCbWriter<256> Writer;

	// Test Bool Values
	{
		Writer.AddBool(true);
		Writer.AddBool(false);

		FCbFieldIterator Fields = Writer.Save();
		CHECKED_IF((ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
		{
			CHECK(Fields.AsBool());
			CHECK_FALSE(Fields.HasError());
			++Fields;
			CHECK_FALSE(Fields.AsBool());
			CHECK_FALSE(Fields.HasError());
		}
	}

	// Test Bool Array/Object Uniformity
	{
		Writer.Reset();

		Writer.BeginArray();
		Writer.AddBool(false);
		Writer.AddBool(false);
		Writer.AddBool(false);
		Writer.EndArray();

		Writer.BeginObject();
		Writer.SetName(ANSITEXTVIEW("B1")).AddBool(false);
		Writer.SetName(ANSITEXTVIEW("B2")).AddBool(false);
		Writer.SetName(ANSITEXTVIEW("B3")).AddBool(false);
		Writer.EndObject();

		FCbFieldIterator Fields = Writer.Save();
		CHECK(ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None);
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::ObjectAttachment", "[ApplicationContextMask][SmokeFilter]")
{
	TCbWriter<256> Writer;

	const FIoHash::ByteArray ZeroBytes{};
	const FIoHash::ByteArray SequentialBytes{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20};

	const FIoHash Values[] = { FIoHash(ZeroBytes), FIoHash(SequentialBytes) };
	for (const FIoHash& Value : Values)
	{
		Writer.AddObjectAttachment(Value);
	}

	FCbFieldIterator Fields = Writer.Save();
	CHECKED_IF((ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
	{
		const FIoHash* CheckValue = Values;
		for (FCbFieldView Field : Fields)
		{
			CHECK(Field.AsObjectAttachment() == *CheckValue++);
			CHECK_FALSE(Field.HasError());
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::BinaryAttachment", "[ApplicationContextMask][SmokeFilter]")
{
	TCbWriter<256> Writer;

	const FIoHash::ByteArray ZeroBytes{};
	const FIoHash::ByteArray SequentialBytes{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20};

	const FIoHash Values[] = { FIoHash(ZeroBytes), FIoHash(SequentialBytes) };
	for (const FIoHash& Value : Values)
	{
		Writer.AddBinaryAttachment(Value);
	}

	FCbFieldIterator Fields = Writer.Save();
	CHECKED_IF((ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
	{
		const FIoHash* CheckValue = Values;
		for (FCbFieldView Field : Fields)
		{
			CHECK(Field.AsBinaryAttachment() == *CheckValue++);
			CHECK_FALSE(Field.HasError());
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::Hash", "[ApplicationContextMask][SmokeFilter]")
{
	TCbWriter<256> Writer;

	const FIoHash::ByteArray ZeroBytes{};
	const FIoHash::ByteArray SequentialBytes{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20};

	const FIoHash Values[] = { FIoHash(ZeroBytes), FIoHash(SequentialBytes) };
	for (const FIoHash& Value : Values)
	{
		Writer.AddHash(Value);
	}

	FCbFieldIterator Fields = Writer.Save();
	CHECKED_IF((ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
	{
		const FIoHash* CheckValue = Values;
		for (FCbFieldView Field : Fields)
		{
			CHECK(Field.AsHash() == *CheckValue++);
			CHECK_FALSE(Field.HasError());
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::Uuid", "[ApplicationContextMask][SmokeFilter]")
{
	TCbWriter<256> Writer;

	const FGuid Values[] = { FGuid(), FGuid::NewGuid() };
	for (const FGuid& Value : Values)
	{
		Writer.AddUuid(Value);
	}

	FCbFieldIterator Fields = Writer.Save();
	CHECKED_IF((ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
	{
		const FGuid* CheckValue = Values;
		for (FCbFieldView Field : Fields)
		{
			CHECK(Field.AsUuid() == *CheckValue++);
			CHECK_FALSE(Field.HasError());
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::DateTime", "[ApplicationContextMask][SmokeFilter]")
{
	TCbWriter<256> Writer;

	const FDateTime Values[] = { FDateTime(0), FDateTime(2020, 5, 13, 15, 10) };
	for (FDateTime Value : Values)
	{
		Writer.AddDateTime(Value);
	}

	FCbFieldIterator Fields = Writer.Save();
	CHECKED_IF((ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
	{
		const FDateTime* CheckValue = Values;
		for (FCbFieldView Field : Fields)
		{
			CHECK(Field.AsDateTime() == *CheckValue++);
			CHECK_FALSE(Field.HasError());
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::TimeSpan", "[ApplicationContextMask][SmokeFilter]")
{
	TCbWriter<256> Writer;

	const FTimespan Values[] = { FTimespan(0), FTimespan(1, 2, 4, 8) };
	for (FTimespan Value : Values)
	{
		Writer.AddTimeSpan(Value);
	}

	FCbFieldIterator Fields = Writer.Save();
	CHECKED_IF((ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
	{
		const FTimespan* CheckValue = Values;
		for (FCbFieldView Field : Fields)
		{
			CHECK(Field.AsTimeSpan() == *CheckValue++);
			CHECK_FALSE(Field.HasError());
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::ObjectId", "[ApplicationContextMask][SmokeFilter]")
{
	TCbWriter<256> Writer;

	const FCbObjectId Values[] = { FCbObjectId(), FCbObjectId(MakeMemoryView<uint8>({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12})) };
	for (const FCbObjectId& Value : Values)
	{
		Writer.AddObjectId(Value);
	}

	FCbFieldIterator Fields = Writer.Save();
	CHECKED_IF((ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
	{
		const FCbObjectId* CheckValue = Values;
		for (FCbFieldView Field : Fields)
		{
			CHECK(Field.AsObjectId() == *CheckValue++);
			CHECK_FALSE(Field.HasError());
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::CustomById", "[ApplicationContextMask][SmokeFilter]")
{
	TCbWriter<256> Writer;

	struct FCustomValue
	{
		uint64 Type;
		TArray<uint8, TInlineAllocator<16>> Bytes;
	};
	const FCustomValue Values[] =
	{
		{ 1, {1, 2, 3} },
		{ MAX_uint64, {4, 5, 6} },
	};

	for (const FCustomValue& Value : Values)
	{
		Writer.AddCustom(Value.Type, MakeMemoryView(Value.Bytes));
	}

	FCbFieldIterator Fields = Writer.Save();
	CHECKED_IF((ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
	{
		const FCustomValue* CheckValue = Values;
		for (FCbFieldView Field : Fields)
		{
			CHECK(Field.AsCustom(CheckValue->Type).EqualBytes(MakeMemoryView(CheckValue->Bytes)));
			CHECK_FALSE(Field.HasError());
			++CheckValue;
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::CustomByName", "[ApplicationContextMask][SmokeFilter]")
{
	TCbWriter<256> Writer;

	struct FCustomValue
	{
		FUtf8StringView Type;
		TArray<uint8, TInlineAllocator<16>> Bytes;
	};
	const FCustomValue Values[] =
	{
		{ UTF8TEXTVIEW("Type1"), {1, 2, 3} },
		{ UTF8TEXTVIEW("Type2"), {4, 5, 6} },
	};

	for (const FCustomValue& Value : Values)
	{
		Writer.AddCustom(Value.Type, MakeMemoryView(Value.Bytes));
	}

	FCbFieldIterator Fields = Writer.Save();
	CHECKED_IF((ValidateCompactBinaryRange(Fields.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None))
	{
		const FCustomValue* CheckValue = Values;
		for (FCbFieldView Field : Fields)
		{
			CHECK(Field.AsCustom(CheckValue->Type).EqualBytes(MakeMemoryView(CheckValue->Bytes)));
			CHECK_FALSE(Field.HasError());
			++CheckValue;
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::Complex", "[ApplicationContextMask][SmokeFilter]")
{
	FCbObject Object;
	FBufferArchive Archive;
	{
		FCbWriter Writer;
		Writer.BeginObject();

		const uint8 LocalField[] = { uint8(ECbFieldType::IntegerPositive | ECbFieldType::HasFieldName), 1, 'I', 42 };
		Writer.AddField(ANSITEXTVIEW("FieldViewCopy"), FCbFieldView(LocalField));
		Writer.AddField(ANSITEXTVIEW("FieldCopy"), FCbField(FSharedBuffer::Clone(MakeMemoryView(LocalField))));

		const uint8 LocalObject[] = { uint8(ECbFieldType::Object | ECbFieldType::HasFieldName), 1, 'O', 7,
			uint8(ECbFieldType::IntegerPositive | ECbFieldType::HasFieldName), 1, 'I', 42,
			uint8(ECbFieldType::Null | ECbFieldType::HasFieldName), 1, 'N' };
		Writer.AddObject(ANSITEXTVIEW("ObjectViewCopy"), FCbObjectView(LocalObject));
		Writer.AddObject(ANSITEXTVIEW("ObjectCopy"), FCbObject(FSharedBuffer::Clone(MakeMemoryView(LocalObject))));

		const uint8 LocalArray[] = { uint8(ECbFieldType::UniformArray | ECbFieldType::HasFieldName), 1, 'A', 4, 2,
			uint8(ECbFieldType::IntegerPositive), 42, 21 };
		Writer.AddArray(ANSITEXTVIEW("ArrayViewCopy"), FCbArrayView(LocalArray));
		Writer.AddArray(ANSITEXTVIEW("ArrayCopy"), FCbArray(FSharedBuffer::Clone(MakeMemoryView(LocalArray))));

		Writer.AddNull(ANSITEXTVIEW("Null"));

		Writer.BeginObject(ANSITEXTVIEW("Binary"));
		{
			Writer.AddBinary(ANSITEXTVIEW("Empty"), FMemoryView());
			Writer.AddBinary(ANSITEXTVIEW("Value"), MakeMemoryView("BinaryValue"));
			Writer.AddBinary(ANSITEXTVIEW("LargeViewValue"), MakeMemoryView(FString::ChrN(256, TEXT('.'))));
			Writer.AddBinary(ANSITEXTVIEW("LargeValue"), FSharedBuffer::Clone(MakeMemoryView(FString::ChrN(256, TEXT('!')))));
		}
		Writer.EndObject();

		Writer.BeginObject(ANSITEXTVIEW("Strings"));
		{
			Writer.AddString(ANSITEXTVIEW("AnsiString"), ANSITEXTVIEW("AnsiValue"));
			Writer.AddString(ANSITEXTVIEW("WideString"), FString::ChrN(256, TEXT('.')));
			Writer.AddString(ANSITEXTVIEW("EmptyAnsiString"), FAnsiStringView());
			Writer.AddString(ANSITEXTVIEW("EmptyWideString"), FWideStringView());
			Writer.AddString(UTF8TEXTVIEW("EmptyUtf8String"), FUtf8StringView());
			Writer.AddString("AnsiStringLiteral", "AnsiValue");
			Writer.AddString("WideStringLiteral", TEXT("AnsiValue"));
		}
		Writer.EndObject();

		Writer.BeginArray(ANSITEXTVIEW("Integers"));
		{
			Writer.AddInteger(int32(-1));
			Writer.AddInteger(int64(-1));
			Writer.AddInteger(uint32(1));
			Writer.AddInteger(uint64(1));
			Writer.AddInteger(MIN_int32);
			Writer.AddInteger(MAX_int32);
			Writer.AddInteger(MAX_uint32);
			Writer.AddInteger(MIN_int64);
			Writer.AddInteger(MAX_int64);
			Writer.AddInteger(MAX_uint64);
		}
		Writer.EndArray();

		Writer.BeginArray(ANSITEXTVIEW("UniformIntegers"));
		{
			Writer.AddInteger(0);
			Writer.AddInteger(MAX_int32);
			Writer.AddInteger(MAX_uint32);
			Writer.AddInteger(MAX_int64);
			Writer.AddInteger(MAX_uint64);
		}
		Writer.EndArray();

		Writer.AddFloat(ANSITEXTVIEW("Float32"), 1.0f);
		Writer.AddFloat(ANSITEXTVIEW("Float64as32"), 2.0);
		Writer.AddFloat(ANSITEXTVIEW("Float64"), 3.0e100);

		Writer.AddBool(ANSITEXTVIEW("False"), false);
		Writer.AddBool(ANSITEXTVIEW("True"), true);

		Writer.AddObjectAttachment(ANSITEXTVIEW("ObjectAttachment"), FIoHash());
		Writer.AddBinaryAttachment(ANSITEXTVIEW("BinaryAttachment"), FIoHash());
		Writer.AddAttachment(ANSITEXTVIEW("Attachment"), FCbAttachment());

		Writer.AddHash(ANSITEXTVIEW("Hash"), FIoHash());
		Writer.AddUuid(ANSITEXTVIEW("Uuid"), FGuid());

		Writer.AddDateTimeTicks(ANSITEXTVIEW("DateTimeZero"), 0);
		Writer.AddDateTime(ANSITEXTVIEW("DateTime2020"), FDateTime(2020, 5, 13, 15, 10));

		Writer.AddTimeSpanTicks(ANSITEXTVIEW("TimeSpanZero"), 0);
		Writer.AddTimeSpan(ANSITEXTVIEW("TimeSpan"), FTimespan(1, 2, 4, 8));

		Writer.AddObjectId(ANSITEXTVIEW("ObjectIdZero"), FCbObjectId());
		Writer.AddObjectId(ANSITEXTVIEW("ObjectId"), FCbObjectId(MakeMemoryView<uint8>({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12})));

		Writer.BeginObject(ANSITEXTVIEW("NestedObjects"));
		{
			Writer.BeginObject(ANSITEXTVIEW("Empty"));
			Writer.EndObject();

			Writer.BeginObject(ANSITEXTVIEW("Null"));
			Writer.AddNull(ANSITEXTVIEW("Null"));
			Writer.EndObject();
		}
		Writer.EndObject();

		Writer.BeginArray(ANSITEXTVIEW("NestedArrays"));
		{
			Writer.BeginArray();
			Writer.EndArray();

			Writer.BeginArray();
			Writer.AddNull();
			Writer.AddNull();
			Writer.AddNull();
			Writer.EndArray();

			Writer.BeginArray();
			Writer.AddBool(false);
			Writer.AddBool(false);
			Writer.AddBool(false);
			Writer.EndArray();

			Writer.BeginArray();
			Writer.AddBool(true);
			Writer.AddBool(true);
			Writer.AddBool(true);
			Writer.EndArray();
		}
		Writer.EndArray();

		Writer.BeginArray(ANSITEXTVIEW("ArrayOfObjects"));
		{
			Writer.BeginObject();
			Writer.EndObject();

			Writer.BeginObject();
			Writer.AddNull(ANSITEXTVIEW("Null"));
			Writer.EndObject();
		}
		Writer.EndArray();

		Writer.BeginArray(ANSITEXTVIEW("LargeArray"));
		for (int Index = 0; Index < 256; ++Index)
		{
			Writer.AddInteger(Index - 128);
		}
		Writer.EndArray();

		Writer.BeginArray(ANSITEXTVIEW("LargeUniformArray"));
		for (int Index = 0; Index < 256; ++Index)
		{
			Writer.AddInteger(Index);
		}
		Writer.EndArray();

		Writer.BeginArray(ANSITEXTVIEW("NestedUniformArray"));
		for (int Index = 0; Index < 16; ++Index)
		{
			Writer.BeginArray();
			for (int Value = 0; Value < 4; ++Value)
			{
				Writer.AddInteger(Value);
			}
			Writer.EndArray();
		}
		Writer.EndArray();

		Writer.EndObject();
		Object = Writer.Save().AsObject();

		Writer.Save(Archive);
		CHECK(uint64(Archive.Num()) == Writer.GetSaveSize());
	}

	CHECK(ValidateCompactBinary(Object.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None);

	CHECK(ValidateCompactBinary(MakeMemoryView(Archive), ECbValidateMode::All) == ECbValidateError::None);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::OwnedReadOnly", "[ApplicationContextMask][SmokeFilter]")
{
	FCbWriter Writer;
	Writer.BeginObject();
	Writer.EndObject();
	FCbObject Object = Writer.Save().AsObject();
	CHECK(Object.IsOwned());
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::Stream", "[ApplicationContextMask][SmokeFilter]")
{
	FCbObject Object;
	{
		FCbWriter Writer;
		Writer.BeginObject();

		const uint8 LocalField[] = { uint8(ECbFieldType::IntegerPositive | ECbFieldType::HasFieldName), 1, 'I', 42 };
		Writer << ANSITEXTVIEW("FieldCopy") << FCbFieldView(LocalField);

		const uint8 LocalObject[] = { uint8(ECbFieldType::Object | ECbFieldType::HasFieldName), 1, 'O', 7,
			uint8(ECbFieldType::IntegerPositive | ECbFieldType::HasFieldName), 1, 'I', 42,
			uint8(ECbFieldType::Null | ECbFieldType::HasFieldName), 1, 'N' };
		Writer << ANSITEXTVIEW("ObjectCopy") << FCbObjectView(LocalObject);

		const uint8 LocalArray[] = { uint8(ECbFieldType::UniformArray | ECbFieldType::HasFieldName), 1, 'A', 4, 2,
			uint8(ECbFieldType::IntegerPositive), 42, 21 };
		Writer << ANSITEXTVIEW("ArrayCopy") << FCbArrayView(LocalArray);

		Writer << ANSITEXTVIEW("Null") << nullptr;

		Writer << ANSITEXTVIEW("Strings");
		Writer.BeginObject();
		Writer
			<< ANSITEXTVIEW("AnsiString") << ANSITEXTVIEW("AnsiValue")
			<< ANSITEXTVIEW("AnsiStringLiteral") << "AnsiValue"
			<< ANSITEXTVIEW("WideString") << TEXTVIEW("WideValue")
			<< ANSITEXTVIEW("WideStringLiteral") << TEXT("WideValue");
		Writer.EndObject();

		Writer << ANSITEXTVIEW("Integers");
		Writer.BeginArray();
		Writer << int32(-1) << int64(-1) << uint32(1) << uint64(1);
		Writer << SSIZE_T(-1) << SIZE_T(-1) << PTRINT(-1) << UPTRINT(-1);
		Writer.EndArray();

		Writer << ANSITEXTVIEW("Float32") << 1.0f;
		Writer << ANSITEXTVIEW("Float64") << 2.0;

		Writer << ANSITEXTVIEW("False") << false << ANSITEXTVIEW("True") << true;

		Writer << ANSITEXTVIEW("Attachment") << FCbAttachment();

		Writer << ANSITEXTVIEW("Hash") << FIoHash();
		Writer << ANSITEXTVIEW("Uuid") << FGuid();

		Writer << ANSITEXTVIEW("DateTime") << FDateTime(2020, 5, 13, 15, 10);
		Writer << ANSITEXTVIEW("TimeSpan") << FTimespan(1, 2, 4, 8);

		Writer << ANSITEXTVIEW("ObjectIdZero") << FCbObjectId();
		Writer << ANSITEXTVIEW("ObjectId") << FCbObjectId(MakeMemoryView<uint8>({1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}));

		Writer << "LiteralName" << nullptr;

		Writer.EndObject();
		Object = Writer.Save().AsObject();
	}

	CHECK(ValidateCompactBinary(Object.GetOuterBuffer(), ECbValidateMode::All) == ECbValidateError::None);
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("System::Core::Serialization::CbWriter::State", "[ApplicationContextMask][SmokeFilter]")
{
	FCbWriter Writer;

	// Assert on saving an empty writer.
	//uint8 EmptyField[1];
	//Writer.Reset();
	//Writer.Save(MakeMemoryView(EmptyField));

	// Assert on under-sized save buffer.
	//uint8 ZeroFieldSmall[1];
	//Writer.Reset();
	//Writer.AddInteger(0);
	//Writer.Save(MakeMemoryView(ZeroFieldSmall));

	// Assert on over-sized save buffer.
	//uint8 ZeroFieldLarge[3];
	//Writer.Reset();
	//Writer.AddInteger(0);
	//Writer.Save(MakeMemoryView(ZeroFieldLarge));

	// Assert on empty name.
	//Writer.SetName(ANSITEXTVIEW(""));

	// Assert on name after name.
	//Writer.SetName(ANSITEXTVIEW("Field")).SetName(ANSITEXTVIEW("Field"));

	// Assert on missing name.
	//Writer.BeginObject();
	//Writer.AddNull();
	//Writer.EndObject();

	// Assert on name in array.
	//Writer.BeginArray();
	//Writer.SetName(ANSITEXTVIEW("Field"));
	//Writer.EndArray();

	// Assert on save in object.
	//uint8 InvalidObject[1];
	//Writer.Reset();
	//Writer.BeginObject();
	//Writer.Save(MakeMemoryView(InvalidObject));
	//Writer.EndObject();

	// Assert on save in array.
	//uint8 InvalidArray[1];
	//Writer.Reset();
	//Writer.BeginArray();
	//Writer.Save(MakeMemoryView(InvalidArray));
	//Writer.EndArray();

	// Assert on object end with no begin.
	//Writer.EndObject();

	// Assert on array end with no begin.
	//Writer.EndArray();

	// Assert on object end after name with no value.
	//Writer.BeginObject();
	//Writer.SetName(ANSITEXTVIEW("Field"));
	//Writer.EndObject();

	// Assert on writing a field with no value.
	//Writer.Field(FCbFieldView());
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#endif // WITH_LOW_LEVEL_TESTS
